
import inet.node.inet.StandardHost;
import inet.node.inet.Router;
import inet.networklayer.configurator.ipv4.Ipv4NetworkConfigurator;

network AdaptiveNetwork
{
    parameters:
        double r3r5DataRate @unit(bps) = default(100Mbps);
        @display("bgb=1100,650");

    submodules:
        configurator: Ipv4NetworkConfigurator {
            @display("p=80,50");
        }

        controller: AdaptiveRoutingController {
            @display("p=550,50");
        }

        H1: StandardHost {
            parameters:
                numEthInterfaces = 1;
            @display("p=100,280;i=device/pc2");
        }

        H2: StandardHost {
            parameters:
                numEthInterfaces = 1;
            @display("p=1000,280;i=device/pc2");
        }

        H3: StandardHost {
            parameters:
                numEthInterfaces = 1;
            @display("p=400,560;i=device/pc2");
        }

        H4: StandardHost {
            parameters:
                numEthInterfaces = 1;
            @display("p=700,560;i=device/pc2");
        }

        R1: Router {
            parameters:
                numEthInterfaces = 3;
            @display("p=250,280;i=abstract/router");
        }

        R2: Router {
            parameters:
                numEthInterfaces = 3;
            @display("p=450,150;i=abstract/router");
        }

        R3: Router {
            parameters:
                numEthInterfaces = 3;
            @display("p=450,410;i=abstract/router");
        }

        R4: Router {
            parameters:
                numEthInterfaces = 2;
            @display("p=700,150;i=abstract/router");
        }

        R5: Router {
            parameters:
                numEthInterfaces = 4;
            @display("p=700,410;i=abstract/router");
        }

        R6: Router {
            parameters:
                numEthInterfaces = 3;
            @display("p=850,280;i=abstract/router");
        }

    connections:
        // H1 to R1
        H1.ethg[0] <--> { datarate = 100Mbps; delay = 2ms; } <--> R1.ethg[0];

        // Path A
        R1.ethg[1] <--> { datarate = 10Mbps; delay = 5ms; } <--> R2.ethg[0];
        R2.ethg[1] <--> { datarate = 10Mbps; delay = 5ms; } <--> R4.ethg[0];
        R4.ethg[1] <--> { datarate = 10Mbps; delay = 5ms; } <--> R6.ethg[0];

        // Path B
        R1.ethg[2] <--> { datarate = 10Mbps; delay = 5ms; } <--> R3.ethg[0];
        R3.ethg[1] <--> { datarate = parent.r3r5DataRate; delay = 5ms; } <--> R5.ethg[0];
        R5.ethg[1] <--> { datarate = 10Mbps; delay = 5ms; } <--> R6.ethg[1];

        // Cross-link
        R2.ethg[2] <--> { datarate = 10Mbps; delay = 3ms; } <--> R5.ethg[2];

        // Destination
        R6.ethg[2] <--> { datarate = 100Mbps; delay = 2ms; } <--> H2.ethg[0];

        // Background traffic
        H3.ethg[0] <--> { datarate = 100Mbps; delay = 2ms; } <--> R3.ethg[2];
        R5.ethg[3] <--> { datarate = 100Mbps; delay = 2ms; } <--> H4.ethg[0];
}
