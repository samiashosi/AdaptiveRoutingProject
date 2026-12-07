#include <chrono>
#include "AdaptiveRoutingController.h"

#include "inet/networklayer/ipv4/Ipv4RoutingTable.h"
#include "inet/networklayer/ipv4/Ipv4Route.h"
#include "inet/networklayer/ipv4/Ipv4InterfaceData.h"
#include "inet/networklayer/common/InterfaceTable.h"
#include "inet/networklayer/common/NetworkInterface.h"
#include "inet/queueing/contract/IPacketCollection.h"

#include <queue>
#include <limits>
#include <algorithm>
#include <functional>
#include <cmath>
#include <sstream>

Define_Module(AdaptiveRoutingController);

AdaptiveRoutingController::~AdaptiveRoutingController()
{
    cancelAndDelete(tick);
    for (auto& e : edges) {
        delete e.congVec;
        delete e.predVec;
    }
}

// ------------------------------------------------------------
// GRAPH. Costs are ADMINISTRATIVE (like OSPF cost), not the NED delays:
//   Path B  R1-R3-R5-R6 : 3+4+4 = 11  (preferred when the network is calm)
//   Cross   R1-R2-R5-R6 : 5+3+4 = 12
//   Path A  R1-R2-R4-R6 : 5+5+5 = 15
// ------------------------------------------------------------
void AdaptiveRoutingController::initializeNetworkGraph()
{
    edges.clear();
    edges.reserve(14);   // keeps vector addresses stable

    auto addEdge = [this](int from, int to, double cost, const char *queuePath) {
        cModule *queue = getSimulation()->getSystemModule()->getModuleByPath(queuePath);
        if (queue == nullptr)
            throw cRuntimeError("Queue module not found: %s", queuePath);

        auto *coll = dynamic_cast<inet::queueing::IPacketCollection *>(queue);
        if (coll == nullptr)
            throw cRuntimeError("%s is not a packet collection (cannot read queue length)", queuePath);

        Edge e;
        e.from = from;
        e.to = to;
        e.cost = cost;
        e.queue = queue;
        int cap = coll->getMaxNumPackets();
        e.capacity = (cap > 0) ? cap : fallbackCapacity;

        std::string suffix = std::to_string(from) + "_" + std::to_string(to);
        e.congVec = new cOutVector(("congestion_" + suffix).c_str());
        e.predVec = new cOutVector(("predicted_" + suffix).c_str());
        edges.push_back(e);
    };

    // forward direction (H1 -> H2)
    addEdge(1, 2, 5.0, "R1.eth[1].queue");
    addEdge(2, 4, 5.0, "R2.eth[1].queue");
    addEdge(4, 6, 5.0, "R4.eth[1].queue");
    addEdge(1, 3, 3.0, "R1.eth[2].queue");
    addEdge(3, 5, 4.0, "R3.eth[1].queue");
    addEdge(5, 6, 4.0, "R5.eth[1].queue");
    addEdge(2, 5, 3.0, "R2.eth[2].queue");

    // reverse direction
    addEdge(2, 1, 5.0, "R2.eth[0].queue");
    addEdge(4, 2, 5.0, "R4.eth[0].queue");
    addEdge(6, 4, 5.0, "R6.eth[0].queue");
    addEdge(3, 1, 3.0, "R3.eth[0].queue");
    addEdge(5, 3, 4.0, "R5.eth[0].queue");
    addEdge(6, 5, 4.0, "R6.eth[1].queue");
    addEdge(5, 2, 3.0, "R5.eth[2].queue");

    EV << "Adaptive routing graph initialized with " << edges.size() << " directed edges.\n";
}

// ------------------------------------------------------------
// MEASURE + PREDICT. Queue length is read directly (no signals).
// ------------------------------------------------------------
void AdaptiveRoutingController::measureQueues()
{
    for (auto& e : edges) {
        auto *coll = dynamic_cast<inet::queueing::IPacketCollection *>(e.queue);
        double x = std::min(1.0, std::max(0.0, coll->getNumPackets() / e.capacity));
        bool first = e.history.empty();
        e.congestion = x;

        // EWMA with linear trend extrapolation
        if (first) {
            e.ewma = e.prevEwma = x;
        } else {
            e.prevEwma = e.ewma;
            e.ewma = ewmaAlpha * x + (1 - ewmaAlpha) * e.ewma;
        }
        double ewmaPred = e.ewma + predictionHorizon * (e.ewma - e.prevEwma);

        e.history.push_front(x);
        size_t k = ridgeW.empty() ? 1 : ridgeW.size() - 1;
        while (e.history.size() > k) e.history.pop_back();

        double ridgePred = x;
        if (mode == RIDGE) {
            ridgePred = ridgeW.back();
            for (size_t i = 0; i < k; i++) {
                double v = (i < e.history.size()) ? e.history[i] : e.history.back();
                ridgePred += ridgeW[i] * v;
            }
        }

        double p = (mode == EWMA) ? ewmaPred : (mode == RIDGE) ? ridgePred : x;
        e.predicted = std::min(1.0, std::max(0.0, p));

        e.congVec->record(e.congestion);
        e.predVec->record(e.predicted);
    }
}

double AdaptiveRoutingController::effectiveCongestion(const Edge& e) const
{
    return (mode == EWMA || mode == RIDGE) ? e.predicted : e.congestion;
}

double AdaptiveRoutingController::calculateCost(const Edge& e) const
{
    if (mode == STATIC)
        return e.cost;
    return e.cost + congestionWeight * effectiveCongestion(e);
}

double AdaptiveRoutingController::pathCost(const std::vector<int>& path) const
{
    double total = 0.0;
    for (size_t i = 0; i + 1 < path.size(); i++) {
        bool found = false;
        for (const auto& e : edges) {
            if (e.from == path[i] && e.to == path[i + 1]) {
                total += calculateCost(e);
                found = true;
                break;
            }
        }
        if (!found)
            return std::numeric_limits<double>::infinity();
    }
    return total;
}

std::vector<int> AdaptiveRoutingController::weightedDijkstra(int source, int destination)
{
    const double INF = std::numeric_limits<double>::infinity();
    std::vector<double> distance(7, INF);
    std::vector<int> previous(7, -1);
    using Node = std::pair<double, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> pq;

    distance[source] = 0.0;
    pq.push({0.0, source});

    while (!pq.empty()) {
        auto cur = pq.top();
        pq.pop();
        int u = cur.second;
        if (cur.first > distance[u]) continue;
        if (u == destination) break;

        for (const auto& e : edges) {
            if (e.from != u) continue;
            double nc = distance[u] + calculateCost(e);
            if (nc < distance[e.to]) {
                distance[e.to] = nc;
                previous[e.to] = u;
                pq.push({nc, e.to});
            }
        }
    }

    if (distance[destination] == INF)
        return {};

    std::vector<int> path;
    for (int n = destination; n != -1; n = previous[n])
        path.push_back(n);
    std::reverse(path.begin(), path.end());
    return path;
}

void AdaptiveRoutingController::printSelectedPath(const std::vector<int>& path)
{
    EV << "t=" << simTime() << " selected route: ";
    for (size_t i = 0; i < path.size(); i++) {
        EV << "R" << path[i];
        if (i + 1 < path.size()) EV << " -> ";
    }
    EV << "\n";
}

// ------------------------------------------------------------
// INSTALL ROUTE AT R1 (unchanged from your working version)
// ------------------------------------------------------------
bool AdaptiveRoutingController::updateRoute(int nextHop)
{
    cModule *r1 = getModuleByPath("R1");
    cModule *h2 = getModuleByPath("H2");

    if (r1 == nullptr || h2 == nullptr) {
        EV << "ERROR: R1 or H2 module not found.\n";
        return false;
    }

    cModule *nextRouter =
        getModuleByPath(("R" + std::to_string(nextHop)).c_str());

    if (nextRouter == nullptr) {
        EV << "ERROR: Next-hop router not found.\n";
        return false;
    }

    auto *routingTable =
        check_and_cast<inet::Ipv4RoutingTable *>(
            r1->getSubmodule("ipv4")->getSubmodule("routingTable"));

    auto *r1InterfaceTable =
        check_and_cast<inet::InterfaceTable *>(
            r1->getSubmodule("interfaceTable"));

    auto *nextInterfaceTable =
        check_and_cast<inet::InterfaceTable *>(
            nextRouter->getSubmodule("interfaceTable"));

    auto *h2InterfaceTable =
        check_and_cast<inet::InterfaceTable *>(
            h2->getSubmodule("interfaceTable"));

    // R1 eth1 connects to R2; R1 eth2 connects to R3.
    const char *outgoingName =
        (nextHop == 2) ? "eth1" :
        (nextHop == 3) ? "eth2" : nullptr;

    if (outgoingName == nullptr) {
        EV << "ERROR: Unsupported R1 next hop R"
           << nextHop << ".\n";
        return false;
    }

    auto *outgoingInterface =
        r1InterfaceTable->findInterfaceByName(outgoingName);

    auto *neighborInterface =
        nextInterfaceTable->findInterfaceByName("eth0");

    auto *h2Interface =
        h2InterfaceTable->findInterfaceByName("eth0");

    if (outgoingInterface == nullptr ||
        neighborInterface == nullptr ||
        h2Interface == nullptr) {
        EV << "ERROR: Required network interface not found.\n";
        return false;
    }

    auto *neighborIpv4 =
        neighborInterface->findProtocolData<inet::Ipv4InterfaceData>();

    auto *h2Ipv4 =
        h2Interface->findProtocolData<inet::Ipv4InterfaceData>();

    if (neighborIpv4 == nullptr || h2Ipv4 == nullptr) {
        EV << "ERROR: IPv4 interface data not found.\n";
        return false;
    }

    inet::Ipv4Address gateway =
        neighborIpv4->getIPAddress();

    inet::Ipv4Address destination =
        h2Ipv4->getIPAddress();

    auto *route =
        routingTable->findBestMatchingRoute(destination);

    if (route == nullptr) {
        EV << "ERROR: No matching route to H2 found in R1.\n";
        return false;
    }

    route->setInterface(outgoingInterface);
    route->setGateway(gateway);

    EV << "\n========== ROUTE UPDATED ==========\n";
    EV << "Destination H2: " << destination << "\n";
    EV << "Selected next hop: R" << nextHop << "\n";
    EV << "Outgoing interface: " << outgoingName << "\n";
    EV << "Gateway address: " << gateway << "\n";
    EV << "===================================\n";

    return true;
}

// ------------------------------------------------------------
// ONE EVALUATION STEP
// ------------------------------------------------------------

void AdaptiveRoutingController::evaluate()
{
    measureQueues();

    // Detect congestion across all monitored links
    double maxMeasured = 0.0;

    for (const auto& e : edges) {
        maxMeasured = std::max(maxMeasured, e.congestion);
    }

    bool nowCongested = (maxMeasured >= congestionThreshold);

    if (nowCongested != congestedNow) {
        congestedNow = nowCongested;
        onsetVec.record(congestedNow ? 1 : 0);

        if (congestedNow && !firstOnsetSeen) {
            firstOnsetSeen = true;
            firstOnsetTime = simTime().dbl();
        }

        EV << "t=" << simTime()
           << " network congestion "
           << (congestedNow ? "ONSET" : "CLEARED")
           << " (maximum measured occupancy: "
           << maxMeasured << ")\n";
    }

    std::vector<int> best = weightedDijkstra(1, 6);

    if (best.size() < 2) {
        EV << "No valid route from R1 to R6 found.\n";
        return;
    }

    int newHop = best[1];

    // Install initial route
    if (currentHop == -1) {
        printSelectedPath(best);

        if (updateRoute(newHop)) {
            currentHop = newHop;
            hopVec.record(currentHop);
        }
        return;
    }

    // Calculate current route cost
    std::vector<int> rest = weightedDijkstra(currentHop, 6);
    std::vector<int> curPath = {1};
    curPath.insert(curPath.end(), rest.begin(), rest.end());

    double currentCost = std::numeric_limits<double>::infinity();

    if (!rest.empty() &&
        std::find(rest.begin(), rest.end(), 1) == rest.end()) {
        currentCost = pathCost(curPath);
    }

    hopVec.record(currentHop);

    if (mode == STATIC)
        return;

    double bestCost = pathCost(best);

    if (newHop == currentHop) {
        betterCount = 0;
        return;
    }

    if (currentCost - bestCost > hysteresis)
        betterCount++;
    else
        betterCount = 0;

    EV << "t=" << simTime()
       << " current cost " << currentCost
       << ", best cost " << bestCost
       << ", better for " << betterCount
       << "/" << holdIntervals << " intervals\n";

    if (betterCount >= holdIntervals) {
        betterCount = 0;
        printSelectedPath(best);

        if (updateRoute(newHop)) {
            currentHop = newHop;
            numRouteChanges++;

            switchVec.record(currentHop);
            hopVec.record(currentHop);

            if (!firstSwitchSeen) {
                firstSwitchSeen = true;
                firstSwitchTime = simTime().dbl();
            }
        }
    }
}


// ------------------------------------------------------------
// INITIALIZATION / EVENTS / FINISH
// ------------------------------------------------------------
void AdaptiveRoutingController::initialize()
{
    congestionWeight = par("congestionWeight").doubleValue();
    hysteresis = par("hysteresis").doubleValue();
    holdIntervals = par("holdIntervals").intValue();
    startTime = par("startTime").doubleValue();
    updateInterval = par("updateInterval").doubleValue();
    congestionThreshold = par("congestionThreshold").doubleValue();
    ewmaAlpha = par("ewmaAlpha").doubleValue();
    predictionHorizon = par("predictionHorizon").intValue();
    fallbackCapacity = par("fallbackCapacity").intValue();

    std::string m = par("routingMode").stdstringValue();
    if (m == "static") mode = STATIC;
    else if (m == "reactive") mode = REACTIVE;
    else if (m == "ewma") mode = EWMA;
    else if (m == "ridge") mode = RIDGE;
    else throw cRuntimeError("Unknown routingMode '%s' (static|reactive|ewma|ridge)", m.c_str());

    ridgeW.clear();
    std::istringstream iss(par("ridgeCoefficients").stdstringValue());
    double v;
    while (iss >> v) ridgeW.push_back(v);
    if (mode == RIDGE && ridgeW.size() < 2)
        throw cRuntimeError("routingMode=ridge needs ridgeCoefficients = \"w0 ... w(k-1) bias\"");

    currentHop = -1;
    betterCount = 0;
    congestedNow = false;

    hopVec.setName("currentNextHop");
    switchVec.setName("routeChange");
    onsetVec.setName("congestionOnset");

    initializeNetworkGraph();

    tick = new cMessage("routingUpdate");
    scheduleAt(simTime() + startTime, tick);

    EV << "Adaptive Routing Controller initialized, mode=" << m << ".\n";
}

void AdaptiveRoutingController::handleMessage(cMessage *msg)
{
    if (msg != tick)
        return;

    auto start = std::chrono::steady_clock::now();

    evaluate();

    auto end = std::chrono::steady_clock::now();

    double elapsed = std::chrono::duration<double>(end - start).count();

    totalEvalCpuSeconds += elapsed;
    evaluationCount++;

    if (elapsed > maxEvalCpuSeconds)
        maxEvalCpuSeconds = elapsed;

    scheduleAt(simTime() + updateInterval, tick);
}

void AdaptiveRoutingController::finish()
{
    recordScalar("numRouteChanges", numRouteChanges);

    recordScalar("evaluationCount", evaluationCount);
    recordScalar("totalEvalCpuTime_s", totalEvalCpuSeconds);
    recordScalar("averageEvalCpuTime_ms",
        evaluationCount > 0
        ? (totalEvalCpuSeconds / evaluationCount) * 1000.0
        : 0);
    recordScalar("maxEvalCpuTime_ms", maxEvalCpuSeconds * 1000.0);
    recordScalar("firstCongestionOnsetTime", firstOnsetSeen ? firstOnsetTime : -1);
    recordScalar("firstAdaptiveSwitchTime", firstSwitchSeen ? firstSwitchTime : -1);

    if (firstOnsetSeen && firstSwitchSeen)
        recordScalar("firstReactionTime", firstSwitchTime - firstOnsetTime);
}
