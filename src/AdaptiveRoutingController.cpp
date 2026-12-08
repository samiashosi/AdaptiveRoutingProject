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
// INSTALL THE FULL SELECTED PATH.
// Every router on the Dijkstra path (R1 ... R5) gets its route to H2
// pointed at the NEXT router of that path, so packets really follow the
// selected path (not only the first hop at R1).
// Link table: for each directed hop, the outgoing interface on the sender
// and the interface of the receiver that faces the sender (gateway address).
// It follows the connection order in AdaptiveNetwork.ned.
// ------------------------------------------------------------
namespace {
struct HopIf { int from, to; const char *outIf; const char *peerIf; };
const HopIf hopTable[] = {
    {1, 2, "eth1", "eth0"},   // R1.eth1 <-> R2.eth0
    {1, 3, "eth2", "eth0"},   // R1.eth2 <-> R3.eth0
    {2, 4, "eth1", "eth0"},   // R2.eth1 <-> R4.eth0
    {2, 5, "eth2", "eth2"},   // R2.eth2 <-> R5.eth2 (cross-link)
    {3, 5, "eth1", "eth0"},   // R3.eth1 <-> R5.eth0
    {4, 6, "eth1", "eth0"},   // R4.eth1 <-> R6.eth0
    {5, 6, "eth1", "eth1"},   // R5.eth1 <-> R6.eth1
};
}

bool AdaptiveRoutingController::installPath(const std::vector<int>& path)
{
    if (path.size() < 2 || path.front() != 1 || path.back() != 6) {
        EV << "ERROR: installPath needs a path from R1 to R6.\n";
        return false;
    }

    cModule *h2 = getModuleByPath("H2");
    if (h2 == nullptr) {
        EV << "ERROR: H2 module not found.\n";
        return false;
    }
    auto *h2InterfaceTable = check_and_cast<inet::InterfaceTable *>(h2->getSubmodule("interfaceTable"));
    auto *h2Interface = h2InterfaceTable->findInterfaceByName("eth0");
    if (h2Interface == nullptr || h2Interface->findProtocolData<inet::Ipv4InterfaceData>() == nullptr) {
        EV << "ERROR: H2 IPv4 interface data not found.\n";
        return false;
    }
    inet::Ipv4Address destination = h2Interface->findProtocolData<inet::Ipv4InterfaceData>()->getIPAddress();

    // Pass 1: resolve everything first, so a failure never leaves a half-installed path.
    struct Change {
        int router;
        int nextRouter;
        const char *outName;
        inet::Ipv4Route *route;
        inet::NetworkInterface *outIf;
        inet::Ipv4Address gateway;
    };
    std::vector<Change> changes;

    for (size_t i = 0; i + 1 < path.size(); i++) {
        int a = path[i], b = path[i + 1];

        const HopIf *hop = nullptr;
        for (const auto& t : hopTable)
            if (t.from == a && t.to == b) { hop = &t; break; }
        if (hop == nullptr) {
            EV << "ERROR: no link R" << a << " -> R" << b << " in hop table.\n";
            return false;
        }

        cModule *ra = getModuleByPath(("R" + std::to_string(a)).c_str());
        cModule *rb = getModuleByPath(("R" + std::to_string(b)).c_str());
        if (ra == nullptr || rb == nullptr) {
            EV << "ERROR: router module not found (R" << a << " or R" << b << ").\n";
            return false;
        }

        auto *rt = check_and_cast<inet::Ipv4RoutingTable *>(
            ra->getSubmodule("ipv4")->getSubmodule("routingTable"));
        auto *itA = check_and_cast<inet::InterfaceTable *>(ra->getSubmodule("interfaceTable"));
        auto *itB = check_and_cast<inet::InterfaceTable *>(rb->getSubmodule("interfaceTable"));

        auto *outIf = itA->findInterfaceByName(hop->outIf);
        auto *peerIf = itB->findInterfaceByName(hop->peerIf);
        if (outIf == nullptr || peerIf == nullptr) {
            EV << "ERROR: interface not found for R" << a << " -> R" << b << ".\n";
            return false;
        }
        auto *peerIpv4 = peerIf->findProtocolData<inet::Ipv4InterfaceData>();
        if (peerIpv4 == nullptr) {
            EV << "ERROR: IPv4 data missing on R" << b << "." << hop->peerIf << ".\n";
            return false;
        }

        auto *route = rt->findBestMatchingRoute(destination);
        if (route == nullptr) {
            EV << "ERROR: no matching route to H2 in R" << a << ".\n";
            return false;
        }

        changes.push_back({a, b, hop->outIf, route, outIf, peerIpv4->getIPAddress()});
    }

    // Pass 2: apply.
    EV << "\n========== PATH INSTALLED ==========\n";
    for (auto& c : changes) {
        if (c.route->getInterface() != c.outIf || c.route->getGateway() != c.gateway) {
            c.route->setInterface(c.outIf);
            c.route->setGateway(c.gateway);
        }
        EV << "R" << c.router << " -> R" << c.nextRouter << " via " << c.outName
           << ", gateway " << c.gateway << " (dest H2 " << destination << ")\n";
    }
    EV << "====================================\n";
    return true;
}

// ------------------------------------------------------------
// ONE EVALUATION STEP
// ------------------------------------------------------------
void AdaptiveRoutingController::evaluate()
{
    measureQueues();

    std::vector<int> best = weightedDijkstra(1, 6);
    if (best.size() < 2) {
        EV << "No valid route from R1 to R6 found.\n";
        return;
    }
    int newHop = best[1];

    // First evaluation: install the initial path (not counted as a route change)
    if (installedPath.empty()) {
        printSelectedPath(best);
        if (installPath(best)) {
            installedPath = best;
            currentHop = newHop;
            hopVec.record(currentHop);
        }
        return;
    }

    // Path currently in use = the full path last installed in the routers
    const std::vector<int>& curPath = installedPath;
    double currentCost = pathCost(curPath);

    // Congestion onset on the path in use (always MEASURED occupancy, whatever the mode)
    double maxMeasured = 0.0;
    for (size_t i = 0; i + 1 < curPath.size(); i++)
        for (const auto& e : edges)
            if (e.from == curPath[i] && e.to == curPath[i + 1])
                maxMeasured = std::max(maxMeasured, e.congestion);

    bool nowCongested = (maxMeasured >= congestionThreshold);
    if (nowCongested != congestedNow) {
        congestedNow = nowCongested;
        onsetVec.record(congestedNow ? 1 : 0);
        if (congestedNow && !firstOnsetSeen) {
            firstOnsetSeen = true;
            firstOnsetTime = simTime().dbl();
        }
        EV << "t=" << simTime() << " congestion " << (congestedNow ? "ONSET" : "CLEARED")
           << " on current path (max occupancy " << maxMeasured << ")\n";
    }

    hopVec.record(currentHop);

    if (mode == STATIC)
        return;

    double bestCost = pathCost(best);

    if (best == installedPath) {   // same full path, nothing to change
        betterCount = 0;
        return;
    }

    if (currentCost - bestCost > hysteresis)
        betterCount++;
    else
        betterCount = 0;

    EV << "t=" << simTime() << " current cost " << currentCost << ", best cost " << bestCost
       << ", better for " << betterCount << "/" << holdIntervals << " intervals\n";

    if (betterCount >= holdIntervals) {
        betterCount = 0;
        printSelectedPath(best);
        if (installPath(best)) {
            installedPath = best;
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
    installedPath.clear();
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
    evaluate();
    scheduleAt(simTime() + updateInterval, tick);
}

void AdaptiveRoutingController::finish()
{
    recordScalar("numRouteChanges", numRouteChanges);
    recordScalar("firstCongestionOnsetTime", firstOnsetSeen ? firstOnsetTime : -1);
    recordScalar("firstAdaptiveSwitchTime", firstSwitchSeen ? firstSwitchTime : -1);
    if (firstOnsetSeen && firstSwitchSeen)
        recordScalar("firstReactionTime", firstSwitchTime - firstOnsetTime);
}
