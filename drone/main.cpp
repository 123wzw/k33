#include <iostream>
#include <thread>
#include <chrono>
#include <csignal>

#include "websocket_client.h"
#include "webrtc_manager.h"
#include "mavlink_handler.h"

bool g_running = true;

void signalHandler(int signal) {
    std::cout << "Received signal: " << signal << std::endl;
    g_running = false;
}

int main(int argc, char* argv[]) {
    std::cout << "=== Drone Streamer Starting ===" << std::endl;

    gst_init(&argc, &argv);

    signal(SIGINT, signalHandler);

    std::string serverUrl = "ws://localhost:8080";
    if (argc > 1) {
        serverUrl = argv[1];
    }

    WebSocketClient wsClient;
    WebRTCManager webrtcManager;
    MAVLinkHandler mavlinkHandler;

    mavlinkHandler.setCommandCallback([](uint16_t command, const std::vector<float>& params) {
        std::cout << "Processing MAVLink command: " << command << std::endl;

        switch (command) {
            case 22:
                std::cout << ">>> TAKEOFF command received! Altitude: " << params[6] << "m" << std::endl;
                break;
            case 21:
                std::cout << ">>> LAND command received!" << std::endl;
                break;
            case 400:
                std::cout << ">>> ARM command received! Armed: " << (params[0] > 0.5f ? "YES" : "NO") << std::endl;
                break;
            default:
                std::cout << ">>> Unknown command: " << command << std::endl;
                break;
        }
    });

    wsClient.setMessageCallback([&](const std::string& type, JsonNode* payload) {
        std::cout << "Received message: " << type << std::endl;

        if (type == "offer" && JSON_NODE_HOLDS_OBJECT(payload)) {
            JsonObject* obj = json_node_get_object(payload);
            const gchar* sdp = json_object_get_string_member(obj, "sdp");
            if (sdp) {
                webrtcManager.handleOffer(sdp);
            }
        } else if (type == "answer" && JSON_NODE_HOLDS_OBJECT(payload)) {
            JsonObject* obj = json_node_get_object(payload);
            const gchar* sdp = json_object_get_string_member(obj, "sdp");
            if (sdp) {
                webrtcManager.handleAnswer(sdp);
            }
        } else if (type == "candidate" && JSON_NODE_HOLDS_OBJECT(payload)) {
            JsonObject* obj = json_node_get_object(payload);
            const gchar* candidate = json_object_get_string_member(obj, "candidate");
            const gchar* sdpMid = json_object_get_string_member(obj, "sdpMid");
            int sdpMLineIndex = static_cast<int>(json_object_get_int_member(obj, "sdpMLineIndex"));
            if (candidate) {
                webrtcManager.handleCandidate(candidate, sdpMid ? sdpMid : "", sdpMLineIndex);
            }
        } else if (type == "mavlink" && JSON_NODE_HOLDS_VALUE(payload)) {
            std::cout << "Received MAVLink message" << std::endl;
        }
    });

    std::string wsUrl = serverUrl + "/ws/drone";
    std::cout << "Connecting to: " << wsUrl << std::endl;

    if (!wsClient.connect(wsUrl)) {
        std::cerr << "Failed to initiate WebSocket connection" << std::endl;
        return 1;
    }

    std::this_thread::sleep_for(std::chrono::seconds(2));

    if (!wsClient.isConnected()) {
        std::cerr << "WebSocket connection failed" << std::endl;
        return 1;
    }

    std::cout << "Initializing WebRTC..." << std::endl;
    if (!webrtcManager.init(&wsClient)) {
        std::cerr << "Failed to initialize WebRTC" << std::endl;
        return 1;
    }

    std::cout << "Starting video pipeline..." << std::endl;
    webrtcManager.startPipeline();

    std::cout << "=== Drone Streamer Running ===" << std::endl;
    std::cout << "Press Ctrl+C to exit" << std::endl;

    GMainLoop* mainLoop = g_main_loop_new(nullptr, FALSE);

    std::thread loopThread([mainLoop]() {
        g_main_loop_run(mainLoop);
    });

    while (g_running) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    std::cout << "\nShutting down..." << std::endl;

    g_main_loop_quit(mainLoop);
    if (loopThread.joinable()) {
        loopThread.join();
    }
    g_main_loop_unref(mainLoop);

    webrtcManager.stopPipeline();
    wsClient.disconnect();

    std::cout << "=== Drone Streamer Stopped ===" << std::endl;

    return 0;
}
