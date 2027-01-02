#include "query/json_rpc.h"

namespace spice::query {

void begin_response(JsonWriter& json, const Value& id) {
    json.begin_object();
    json.string("jsonrpc", "2.0");
    json.key("id");
    write(json, id);
    json.key("result");
}

void begin_notification(JsonWriter& json, std::string_view method) {
    json.begin_object();
    json.string("jsonrpc", "2.0");
    json.string("method", method);
    json.key("params");
}

std::string error_response(const Value& id, std::int64_t code, std::string_view message) {
    JsonWriter json;
    json.begin_object();
    json.string("jsonrpc", "2.0");
    json.key("id");
    write(json, id);
    json.key("error");
    json.begin_object();
    json.key("code");
    json.integer(code);
    json.string("message", message);
    json.end_object();
    json.end_object();
    return json.take();
}

} // namespace spice::query
