#pragma once

#include <string>
#include <functional>
#include <mutex>
#include <memory>
#include <json-glib/json-glib.h>
#include <libsoup/soup.h>

class WebSocketClient {
public:
    using MessageCallback = std::function<void(const std::string& type, JsonNode* payload)>;

    WebSocketClient();
    ~WebSocketClient();

    bool connect(const std::string& url);
    void disconnect();
    bool isConnected() const;

    void sendMessage(const std::string& type, JsonNode* payload);
    void sendMessage(const std::string& type, const std::string& payloadStr);

    void setMessageCallback(MessageCallback callback);

private:
    static void onWebSocketConnected(GObject* source, GAsyncResult* res, gpointer userData);
    static void onWebSocketMessage(SoupWebsocketConnection* conn, gint type, GBytes* message, gpointer userData);
    static void onWebSocketClosed(SoupWebsocketConnection* conn, gpointer userData);

    SoupSession* session_;
    SoupWebsocketConnection* connection_;
    MessageCallback messageCallback_;
    std::mutex mutex_;
    bool connected_;
};
