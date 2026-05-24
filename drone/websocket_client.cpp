#include "websocket_client.h"
#include <iostream>

WebSocketClient::WebSocketClient()
    : session_(nullptr)
    , connection_(nullptr)
    , connected_(false) {
    session_ = soup_session_new();
}

WebSocketClient::~WebSocketClient() {
    disconnect();
    if (session_) {
        g_object_unref(session_);
    }
}

bool WebSocketClient::connect(const std::string& url) {
    std::lock_guard<std::mutex> lock(mutex_);

    GError* error = nullptr;
    SoupMessage* msg = soup_message_new("GET", url.c_str());

    if (!msg) {
        std::cerr << "Failed to create message for: " << url << std::endl;
        return false;
    }

    soup_session_websocket_connect_async(
        session_, msg, nullptr, nullptr, nullptr,
        onWebSocketConnected, this
    );

    g_object_unref(msg);
    return true;
}

void WebSocketClient::disconnect() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (connection_) {
        soup_websocket_connection_close(connection_, 1000, "Disconnecting");
        g_object_unref(connection_);
        connection_ = nullptr;
    }
    connected_ = false;
}

bool WebSocketClient::isConnected() const {
    return connected_;
}

void WebSocketClient::sendMessage(const std::string& type, JsonNode* payload) {
    JsonBuilder* builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "type");
    json_builder_add_string_value(builder, type.c_str());
    json_builder_set_member_name(builder, "payload");

    if (payload) {
        json_builder_add_value(builder, payload);
    } else {
        json_builder_add_null_value(builder);
    }

    json_builder_end_object(builder);

    JsonGenerator* gen = json_generator_new();
    json_generator_set_root(gen, json_builder_get_root(builder));
    gchar* json_str = json_generator_to_data(gen, nullptr);

    sendMessage(type, json_str);

    g_free(json_str);
    g_object_unref(gen);
    g_object_unref(builder);
}

void WebSocketClient::sendMessage(const std::string& type, const std::string& payloadStr) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!connection_ || !connected_) {
        std::cerr << "WebSocket not connected, cannot send message: " << type << std::endl;
        return;
    }

    GError* error = nullptr;
    soup_websocket_connection_send_text(connection_, payloadStr.c_str());
}

void WebSocketClient::setMessageCallback(MessageCallback callback) {
    messageCallback_ = callback;
}

void WebSocketClient::onWebSocketConnected(GObject* source, GAsyncResult* res, gpointer userData) {
    WebSocketClient* self = static_cast<WebSocketClient*>(userData);
    GError* error = nullptr;

    SoupWebsocketConnection* conn = soup_session_websocket_connect_finish(
        SOUP_SESSION(source), res, &error
    );

    if (!conn) {
        std::cerr << "WebSocket connection failed: " << (error ? error->message : "unknown error") << std::endl;
        if (error) g_error_free(error);
        return;
    }

    std::lock_guard<std::mutex> lock(self->mutex_);
    self->connection_ = conn;
    self->connected_ = true;

    g_signal_connect(conn, "message", G_CALLBACK(onWebSocketMessage), self);
    g_signal_connect(conn, "closed", G_CALLBACK(onWebSocketClosed), self);

    std::cout << "WebSocket connected successfully" << std::endl;
}

void WebSocketClient::onWebSocketMessage(SoupWebsocketConnection* conn, gint type, GBytes* message, gpointer userData) {
    WebSocketClient* self = static_cast<WebSocketClient*>(userData);

    if (type != SOUP_WEBSOCKET_DATA_TEXT) {
        return;
    }

    gsize size;
    const gchar* data = static_cast<const gchar*>(g_bytes_get_data(message, &size));
    std::string jsonStr(data, size);

    JsonParser* parser = json_parser_new();
    GError* error = nullptr;

    if (!json_parser_load_from_data(parser, jsonStr.c_str(), jsonStr.size(), &error)) {
        std::cerr << "Failed to parse JSON: " << (error ? error->message : "unknown error") << std::endl;
        if (error) g_error_free(error);
        g_object_unref(parser);
        return;
    }

    JsonNode* root = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root)) {
        g_object_unref(parser);
        return;
    }

    JsonObject* obj = json_node_get_object(root);
    const gchar* msgType = json_object_get_string_member(obj, "type");
    JsonNode* payload = json_object_get_member(obj, "payload");

    if (msgType && self->messageCallback_) {
        self->messageCallback_(msgType, payload);
    }

    g_object_unref(parser);
}

void WebSocketClient::onWebSocketClosed(SoupWebsocketConnection* conn, gpointer userData) {
    WebSocketClient* self = static_cast<WebSocketClient*>(userData);
    std::lock_guard<std::mutex> lock(self->mutex_);
    self->connected_ = false;
    std::cout << "WebSocket closed" << std::endl;
}
