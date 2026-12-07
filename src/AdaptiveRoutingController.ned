simple AdaptiveRoutingController
{
    parameters:
        // Cost of an edge = administrative cost (ms) + congestionWeight * congestion(0..1)
        double congestionWeight = default(20);

        // Route switch only if best path is cheaper than current path by more than this ...
        double hysteresis = default(0.5);
        // ... for this many consecutive evaluation intervals
        int holdIntervals = default(2);

        double startTime @unit(s) = default(1s);
        double updateInterval @unit(s) = default(0.1s);

        // "static"   : Dijkstra on fixed costs once, never changes (OSPF-like baseline)
        // "reactive" : Dijkstra on measured queue occupancy
        // "ewma"     : Dijkstra on EWMA(+trend) predicted occupancy
        // "ridge"    : Dijkstra on Ridge-regression predicted occupancy
        string routingMode = default("reactive");

        // Measured congestion on the current path above this = congestion onset
        double congestionThreshold = default(0.25);

        // EWMA predictor
        double ewmaAlpha = default(0.5);
        int predictionHorizon = default(1);   // steps of updateInterval

        // Ridge predictor: "w0 w1 ... w(k-1) bias", w0 applies to the newest sample
        string ridgeCoefficients = default("");

        // Used when a queue has no packet limit
        int fallbackCapacity = default(1000);

        // Unused (kept so old ini configs still load)
        double q12 = default(0.8);
        double q24 = default(0.8);
        double q46 = default(0.8);
        double q13 = default(0.1);
        double q35 = default(0.1);
        double q56 = default(0.1);
        double q25 = default(0.5);

        @class(AdaptiveRoutingController);
}
