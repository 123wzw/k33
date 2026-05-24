#pragma once

#include <string>
#include <functional>
#include <memory>
#include <gst/gst.h>
#include <gst/sdp/sdp.h>
#include <gst/webrtc/webrtc.h>

#include "websocket_client.h"

class WebRTCManager {
public:
    WebRTCManager();
    ~WebRTCManager();

    bool init(WebSocketClient* wsClient);
    void startPipeline();
    void stopPipeline();

    void handleOffer(const std::string& sdp);
    void handleAnswer(const std::string& sdp);
    void handleCandidate(const std::string& candidate, const std::string& sdpMid, int sdpMLineIndex);

private:
    static void onNegotiationNeeded(GstElement* webrtc, gpointer userData);
    static void onIceCandidate(GstElement* webrtc, guint mline, const gchar* mid, const gchar* candidate, gpointer userData);
    static void onIceConnectionChange(GstElement* webrtc, GParamSpec* pspec, gpointer userData);
    static void onConnectionStateChange(GstElement* webrtc, GParamSpec* pspec, gpointer userData);
    static gboolean onBusMessage(GstBus* bus, GstMessage* message, gpointer userData);
    static gboolean onBitrateAdjust(gpointer userData);

    void adjustBitrateForNetwork();
    void requestKeyframe();

    void createAndSendOffer();
    void sendAnswer(const std::string& sdp);
    void sendCandidate(const std::string& candidate, const std::string& sdpMid, int sdpMLineIndex);

    GstElement* pipeline_;
    GstElement* webrtcbin_;
    GstElement* v4l2src_;
    GstElement* videoconvert_;
    GstElement* videoscale_;
    GstElement* capsfilter_;
    GstElement* x264enc_;
    GstElement* rtph264pay_;
    GstElement* rtpjitterbuffer_;
    GstElement* ulpfecenc_;
    GstElement* rtpstorage_;
    GstElement* fecsession_;
    GstBus* bus_;

    int keyframeInterval_;
    int targetBitrate_;

    WebSocketClient* wsClient_;
    bool initialized_;
    std::string stunServer_;
};
