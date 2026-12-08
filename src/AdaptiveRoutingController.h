#ifndef ADAPTIVEROUTINGCONTROLLER_H
#define ADAPTIVEROUTINGCONTROLLER_H

#include <omnetpp.h>
#include <deque>
#include <string>
#include <vector>

using namespace omnetpp;

class AdaptiveRoutingController : public cSimpleModule
{
  private:
    struct Edge {
        int from = 0;
        int to = 0;
        double cost = 0;          // administrative cost (ms)
        double capacity = 1000;   // queue limit (packets)
        cModule *queue = nullptr;

        double congestion = 0;    // measured occupancy 0..1
        double predicted = 0;     // predicted occupancy 0..1
        double ewma = 0, prevEwma = 0;
        std::deque<double> history;   // newest first

        cOutVector *congVec = nullptr;
        cOutVector *predVec = nullptr;
    };

    enum Mode { STATIC, REACTIVE, EWMA, RIDGE };

    std::vector<Edge> edges;
    Mode mode = REACTIVE;

    double congestionWeight = 20, hysteresis = 0.5;
    int holdIntervals = 2;
    double startTime = 1, updateInterval = 0.1;
    double congestionThreshold = 0.25;
    double ewmaAlpha = 0.5;
    int predictionHorizon = 1;
    int fallbackCapacity = 1000;
    std::vector<double> ridgeW;   // last element = bias

    int currentHop = -1;          // R1 next hop currently installed (2 or 3)
    std::vector<int> installedPath;   // full R1..R6 path currently installed in the routers
    int betterCount = 0;
    bool congestedNow = false;
    bool firstOnsetSeen = false, firstSwitchSeen = false;
    double firstOnsetTime = -1, firstSwitchTime = -1;
    long numRouteChanges = 0;

    cMessage *tick = nullptr;
    cOutVector hopVec, switchVec, onsetVec;

    void initializeNetworkGraph();
    void measureQueues();
    double effectiveCongestion(const Edge& e) const;
    double calculateCost(const Edge& e) const;
    double pathCost(const std::vector<int>& path) const;
    std::vector<int> weightedDijkstra(int source, int destination);
    void printSelectedPath(const std::vector<int>& path);
    bool installPath(const std::vector<int>& path);
    void evaluate();

  public:
    virtual ~AdaptiveRoutingController();

  protected:
    virtual void initialize() override;
    virtual void handleMessage(cMessage *msg) override;
    virtual void finish() override;
};

#endif
