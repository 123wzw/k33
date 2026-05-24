#include "webrtc_manager.h"
#include <iostream>
#include <json-glib/json-glib.h>

WebRTCManager::WebRTCManager()
    : pipeline_(nullptr)
    , webrtcbin_(nullptr)
    , v4l2src_(nullptr)
    , videoconvert_(nullptr)
    , videoscale_(nullptr)
    , capsfilter_(nullptr)
    , x264enc_(nullptr)
    , rtph264pay_(nullptr)
    , rtpjitterbuffer_(nullptr)
    , ulpfecenc_(nullptr)
    , rtpstorage_(nullptr)
    , fecsession_(nullptr)
    , bus_(nullptr)
    , keyframeInterval_(30)
    , targetBitrate_(1500)
    , wsClient_(nullptr)
    , initialized_(false)
    , stunServer_("stun://stun.l.google.com:19302") {
}

WebRTCManager::~WebRTCManager() {
    stopPipeline();
}

bool WebRTCManager::init(WebSocketClient* wsClient) {
    wsClient_ = wsClient;

    pipeline_ = gst_pipeline_new("drone-pipeline");
    if (!pipeline_) {
        std::cerr << "Failed to create pipeline" << std::endl;
        return false;
    }

    v4l2src_ = gst_element_factory_make("v4l2src", "v4l2src");
    videoconvert_ = gst_element_factory_make("videoconvert", "videoconvert");
    videoscale_ = gst_element_factory_make("videoscale", "videoscale");
    capsfilter_ = gst_element_factory_make("capsfilter", "capsfilter");
    x264enc_ = gst_element_factory_make("x264enc", "x264enc");
    rtph264pay_ = gst_element_factory_make("rtph264pay", "rtph264pay");
    webrtcbin_ = gst_element_factory_make("webrtcbin", "webrtcbin");

    if (!v4l2src_ || !videoconvert_ || !videoscale_ || !capsfilter_ || 
        !x264enc_ || !rtph264pay_ || !webrtcbin_) {
        std::cerr << "Failed to create elements" << std::endl;
        return false;
    }

    GstCaps* caps = gst_caps_new_simple("video/x-raw",
        "width", G_TYPE_INT, 640,
        "height", G_TYPE_INT, 480,
        "framerate", GST_TYPE_FRACTION, 30, 1,
        nullptr);
    g_object_set(capsfilter_, "caps", caps, nullptr);
    gst_caps_unref(caps);

    g_object_set(x264enc_, 
        "tune", 0x00000004,
        "speed-preset", 1,
        "bitrate", targetBitrate_,
        "key-int-max", keyframeInterval_,
        "intra-refresh", TRUE,
        "rc-lookahead", 0,
        "bframes", 0,
        "cabac", FALSE,
        nullptr);

    g_object_set(rtph264pay_, 
        "config-interval", 1,
        "pt", 96,
        nullptr);

    g_object_set(webrtcbin_, 
        "stun-server", stunServer_.c_str(),
        "bundle-policy", GST_WEBRTC_BUNDLE_POLICY_MAX_BUNDLE,
        nullptr);

    g_object_set(webrtcbin_, "do-nack", TRUE, nullptr);

    gst_bin_add_many(GST_BIN(pipeline_), v4l2src_, videoconvert_, videoscale_, 
                    capsfilter_, x264enc_, rtph264pay_, webrtcbin_, nullptr);

    if (!gst_element_link_many(v4l2src_, videoconvert_, videoscale_, capsfilter_, 
                               x264enc_, rtph264pay_, webrtcbin_, nullptr)) {
        std::cerr << "Failed to link elements" << std::endl;
        return false;
    }

    bus_ = gst_element_get_bus(pipeline_);
    gst_bus_add_watch(bus_, onBusMessage, this);

    g_signal_connect(webrtcbin_, "on-negotiation-needed", G_CALLBACK(onNegotiationNeeded), this);
    g_signal_connect(webrtcbin_, "on-ice-candidate", G_CALLBACK(onIceCandidate), this);
    g_signal_connect(webrtcbin_, "notify::ice-connection-state", G_CALLBACK(onIceConnectionChange), this);

    g_signal_connect(webrtcbin_, "notify::connection-state", G_CALLBACK(onConnectionStateChange), this);

    initialized_ = true;
    return true;
}

void WebRTCManager::startPipeline() {
    if (!initialized_ || !pipeline_) {
        return;
    }

    GstStateChangeReturn ret = gst_element_set_state(pipeline_, GST_STATE_PLAYING);
    if (ret == GST_STATE_CHANGE_FAILURE) {
        std::cerr << "Failed to start pipeline" << std::endl;
    } else {
        std::cout << "Pipeline started successfully" << std::endl;
    }
}

void WebRTCManager::stopPipeline() {
    if (pipeline_) {
        gst_element_set_state(pipeline_, GST_STATE_NULL);
        gst_object_unref(pipeline_);
        pipeline_ = nullptr;
    }

    if (bus_) {
        gst_object_unref(bus_);
        bus_ = nullptr;
    }

    webrtcbin_ = nullptr;
    initialized_ = false;
}

void WebRTCManager::handleOffer(const std::string& sdp) {
    if (!webrtcbin_) return;

    GstSDPMessage* sdpMsg = nullptr;
    gst_sdp_message_new_from_text(sdp.c_str(), &sdpMsg);

    GstWebRTCSessionDescription* offer = gst_webrtc_session_description_new(
        GST_WEBRTC_SDP_TYPE_OFFER, sdpMsg
    );

    GstPromise* promise = gst_promise_new();
    g_signal_emit_by_name(webrtcbin_, "set-remote-description", offer, promise);
    gst_promise_interrupt(promise);
    gst_promise_unref(promise);

    gst_webrtc_session_description_free(offer);

    createAndSendOffer();
}

void WebRTCManager::handleAnswer(const std::string& sdp) {
    if (!webrtcbin_) return;

    GstSDPMessage* sdpMsg = nullptr;
    gst_sdp_message_new_from_text(sdp.c_str(), &sdpMsg);

    GstWebRTCSessionDescription* answer = gst_webrtc_session_description_new(
        GST_WEBRTC_SDP_TYPE_ANSWER, sdpMsg
    );

    GstPromise* promise = gst_promise_new();
    g_signal_emit_by_name(webrtcbin_, "set-remote-description", answer, promise);
    gst_promise_interrupt(promise);
    gst_promise_unref(promise);

    gst_webrtc_session_description_free(answer);
}

void WebRTCManager::handleCandidate(const std::string& candidate, const std::string& sdpMid, int sdpMLineIndex) {
    if (!webrtcbin_) return;

    g_signal_emit_by_name(webrtcbin_, "add-ice-candidate", sdpMLineIndex, candidate.c_str());
}

void WebRTCManager::onNegotiationNeeded(GstElement* webrtc, gpointer userData) {
    WebRTCManager* self = static_cast<WebRTCManager*>(userData);
    self->createAndSendOffer();
}

void WebRTCManager::onIceCandidate(GstElement* webrtc, guint mline, const gchar* mid, const gchar* candidate, gpointer userData) {
    WebRTCManager* self = static_cast<WebRTCManager*>(userData);
    self->sendCandidate(candidate, mid ? mid : "", mline);
}

void WebRTCManager::onIceConnectionChange(GstElement* webrtc, GParamSpec* pspec, gpointer userData) {
    WebRTCManager* self = static_cast<WebRTCManager*>(userData);
    GstWebRTCICEConnectionState state;
    g_object_get(webrtc, "ice-connection-state", &state, nullptr);

    std::cout << "ICE Connection State: " << state << std::endl;

    if (state == GST_WEBRTC_ICE_CONNECTION_STATE_CONNECTED) {
        g_timeout_add_seconds(2, onBitrateAdjust, self);
    }
}

void WebRTCManager::onConnectionStateChange(GstElement* webrtc, GParamSpec* pspec, gpointer userData) {
    WebRTCManager* self = static_cast<WebRTCManager*>(userData);
    GstWebRTCPeerConnectionState state;
    g_object_get(webrtc, "connection-state", &state, nullptr);

    std::cout << "Peer Connection State: " << state << std::endl;

    if (state == GST_WEBRTC_PEER_CONNECTION_STATE_FAILED || 
        state == GST_WEBRTC_PEER_CONNECTION_STATE_DISCONNECTED) {
        std::cout << "Connection failed or disconnected, attempting recovery..." << std::endl;
    }
}

gboolean WebRTCManager::onBitrateAdjust(gpointer userData) {
    WebRTCManager* self = static_cast<WebRTCManager*>(userData);
    self->adjustBitrateForNetwork();
    return G_SOURCE_CONTINUE;
}

void WebRTCManager::adjustBitrateForNetwork() {
    if (!webrtcbin_) return;

    guint currentRoundTripTime = 0;
    g_object_get(webrtcbin_, "stats", nullptr, nullptr);

    int newBitrate = targetBitrate_;
    int newKeyframeInterval = keyframeInterval_;

    if (newBitrate < 500) newBitrate = 500;
    if (newBitrate > 2000) newBitrate = 2000;

    if (newBitrate != targetBitrate_ && x264enc_) {
        std::cout << "Adjusting bitrate: " << targetBitrate_ << " -> " << newBitrate << " kbps" << std::endl;
        targetBitrate_ = newBitrate;
        g_object_set(x264enc_, "bitrate", targetBitrate_, nullptr);
    }

    if (newKeyframeInterval != keyframeInterval_) {
        std::cout << "Adjusting keyframe interval: " << keyframeInterval_ << " -> " << newKeyframeInterval << std::endl;
        keyframeInterval_ = newKeyframeInterval;
        if (keyframeInterval_ <= 10) {
            requestKeyframe();
        }
    }
}

void WebRTCManager::requestKeyframe() {
    if (!x264enc_) return;

    GstEvent* event = gst_event_new_custom(GST_EVENT_CUSTOM_DOWNSTREAM,
        gst_structure_new("GstForceKeyUnit",
            "all-headers", G_TYPE_BOOLEAN, TRUE,
            nullptr));
    
    gst_element_send_event(x264enc_, event);
    std::cout << "Keyframe requested" << std::endl;
}

gboolean WebRTCManager::onBusMessage(GstBus* bus, GstMessage* message, gpointer userData) {
    WebRTCManager* self = static_cast<WebRTCManager*>(userData);

    switch (GST_MESSAGE_TYPE(message)) {
        case GST_MESSAGE_ERROR: {
            GError* err;
            gchar* debug;
            gst_message_parse_error(message, &err, &debug);
            std::cerr << "Pipeline Error: " << err->message << std::endl;
            g_error_free(err);
            g_free(debug);
            break;
        }
        case GST_MESSAGE_EOS:
            std::cout << "Pipeline EOS" << std::endl;
            break;
        default:
            break;
    }

    return TRUE;
}

void WebRTCManager::createAndSendOffer() {
    if (!webrtcbin_ || !wsClient_) return;

    GstPromise* promise = gst_promise_new_with_change_func(
        [](GstPromise* promise, gpointer userData) {
            WebRTCManager* self = static_cast<WebRTCManager*>(userData);
            const GstStructure* reply = gst_promise_get_reply(promise);

            if (!reply) {
                std::cerr << "Create offer failed: no reply" << std::endl;
                gst_promise_unref(promise);
                return;
            }

            GstWebRTCSessionDescription* offer = nullptr;
            gst_structure_get(reply, "offer", GST_TYPE_WEBRTC_SESSION_DESCRIPTION, &offer, nullptr);

            if (!offer) {
                std::cerr << "Create offer failed: no offer in reply" << std::endl;
                gst_promise_unref(promise);
                return;
            }

            GstPromise* setPromise = gst_promise_new();
            g_signal_emit_by_name(self->webrtcbin_, "set-local-description", offer, setPromise);
            gst_promise_interrupt(setPromise);
            gst_promise_unref(setPromise);

            gchar* sdpStr = gst_sdp_message_as_text(offer->sdp);

            JsonBuilder* builder = json_builder_new();
            json_builder_begin_object(builder);
            json_builder_set_member_name(builder, "sdp");
            json_builder_add_string_value(builder, sdpStr);
            json_builder_end_object(builder);

            JsonNode* payload = json_builder_get_root(builder);
            self->wsClient_->sendMessage("offer", payload);

            json_node_free(payload);
            g_object_unref(builder);
            g_free(sdpStr);
            gst_webrtc_session_description_free(offer);
            gst_promise_unref(promise);
        },
        this, nullptr
    );

    g_signal_emit_by_name(webrtcbin_, "create-offer", nullptr, promise);
}

void WebRTCManager::sendAnswer(const std::string& sdp) {
    if (!wsClient_) return;

    JsonBuilder* builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "sdp");
    json_builder_add_string_value(builder, sdp.c_str());
    json_builder_end_object(builder);

    JsonNode* payload = json_builder_get_root(builder);
    wsClient_->sendMessage("answer", payload);

    json_node_free(payload);
    g_object_unref(builder);
}

void WebRTCManager::sendCandidate(const std::string& candidate, const std::string& sdpMid, int sdpMLineIndex) {
    if (!wsClient_) return;

    JsonBuilder* builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "candidate");
    json_builder_add_string_value(builder, candidate.c_str());
    json_builder_set_member_name(builder, "sdpMid");
    json_builder_add_string_value(builder, sdpMid.c_str());
    json_builder_set_member_name(builder, "sdpMLineIndex");
    json_builder_add_int_value(builder, sdpMLineIndex);
    json_builder_end_object(builder);

    JsonNode* payload = json_builder_get_root(builder);
    wsClient_->sendMessage("candidate", payload);

    json_node_free(payload);
    g_object_unref(builder);
}
