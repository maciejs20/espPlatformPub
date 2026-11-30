// Fault notifier routes (sms-alerts.md §GUI, docs/contract.md §31): GET status and GET catalogue open once a password
// is set (allow_read), POST settings and POST test behind require_auth() (session and CSRF). Paths come from the
// product's notify::kRoutes; access levels as notify::route_access(). With the HTTPS channels (since 0.43.0) also POST
// check behind require_auth(). Compiled only with notify/notify_product.h. httpd task.

#if __has_include("notify/notify_product.h")

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include "app/app_config.h"
#include "notify/notify_internal.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{

namespace
{

// GET status: the stored settings (read now) in front of the state the owner task published last.
esp_err_t handle_status(httpd_req_t *req)
{
  if (!allow_read(req))
  {
    return send_error(req, 401, kReadRefusedText);
  }
  std::size_t length = 0;
  const psram::Array<char> body = notify::copy_status(length);
  if (body == nullptr)
  {
    return send_error(req, 503, notify::kNotReadyText);
  }
  return send_json_text(req, 200, body.get(), length);
}

// GET catalogue: every catalogue entry with its default and chosen severity and switch.
esp_err_t handle_catalog(httpd_req_t *req)
{
  if (!allow_read(req))
  {
    return send_error(req, 401, kReadRefusedText);
  }
  notify::Settings settings;
  if (!notify::settings_copy(settings))
  {
    return send_error(req, 503, notify::kBusyText);
  }
  JsonDocument doc(psram::json());
  notify::catalog_json(notify::kConfig.catalogue, settings, doc["catalog"].to<JsonArray>());
  return send_json(req, 200, doc);
}

// Body limit of the settings POST: every selectable code of the product's catalogue changed plus every other member
// at its maximum (notify::settings_body_max); above the generic limit once a catalogue has more than a few codes.
constexpr std::size_t kSettingsBodyMax = notify::settings_body_max(notify::kConfig.catalogue);
static_assert(notify::kSettingsOtherMax >= cfg::kHttpMaxJsonBody,
              "the non-code part must cover the generic body limit");

// POST settings: a partial object merged over the stored settings, validated, written and applied at once.
esp_err_t handle_settings(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument body(psram::json());
  if (!read_json(req, body, kSettingsBodyMax))
  {
    return ESP_OK;
  }
  const notify::SaveOutcome outcome = notify::save_settings(body.as<JsonObjectConst>());
  const notify::RequestReply reply =
      notify::save_reply(outcome, notify::kConfig.windows, notify::internal::kBuildConfig.zte);
  if (reply.status != 200)
  {
    return send_error(req, reply.status, reply.text, reply.field);
  }
  JsonDocument doc;
  doc["ok"] = true;
  doc["message"] = reply.text;
  return send_json(req, 200, doc);
}

// POST test: `{}` (members ignored; the saved recipient is used) handed to the owner task; 200 {ok, message, id} once the message is queued.
esp_err_t handle_test(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument body;
  if (!read_json(req, body))
  {
    return ESP_OK;
  }
  const notify::TestAnswer answer = notify::request_test();
  const notify::RequestReply reply = notify::test_reply(answer.reply, notify::kKeys);
  if (reply.status != 200)
  {
    return send_error(req, reply.status, reply.text, reply.field);
  }
  JsonDocument doc;
  doc["ok"] = true;
  doc["message"] = notify::test_queued_text(answer.text);
  doc["id"] = answer.id;
  return send_json(req, 200, doc);
}

#if NOTIFY_HTTPS_ON
// POST check: {channel, <the channel's credentials>?} over the stored ones; 200 {ok, detail} also when the check
// failed or did not end in time (`timeout after 8 s`), 400 {error, field}, 404 before the owner's first pass.
esp_err_t handle_check(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument body;
  if (!read_json(req, body))
  {
    return ESP_OK;
  }
  const notify::internal::HttpsCheck answer = notify::internal::https_check(body.as<JsonObjectConst>());
  if (answer.reply.status != 200)
  {
    return send_error(req, answer.reply.status, answer.reply.text,
                      answer.field.empty() ? nullptr : answer.field.c_str());
  }
  JsonDocument doc;
  doc["ok"] = answer.ok;
  doc["detail"] = answer.detail;
  return send_json(req, 200, doc);
}
#endif

} // namespace

// See web/routes.h.
void register_notify(httpd_handle_t server)
{
  const httpd_uri_t routes[] = {
      { notify::kRoutes.status, HTTP_GET, handle_status, nullptr },
      { notify::kRoutes.catalog, HTTP_GET, handle_catalog, nullptr },
      { notify::kRoutes.settings, HTTP_POST, handle_settings, nullptr },
      { notify::kRoutes.test, HTTP_POST, handle_test, nullptr },
#if NOTIFY_HTTPS_ON
      { notify::kRoutes.check, HTTP_POST, handle_check, nullptr },
#endif
  };
  static_assert(sizeof routes / sizeof routes[0] == kNotifyRoutes, "kNotifyRoutes counts the notifier routes");
  for (const httpd_uri_t &route : routes)
  {
    register_route(server, route);
  }
}

} // namespace web

#endif
