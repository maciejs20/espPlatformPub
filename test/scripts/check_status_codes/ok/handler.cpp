// Fixture: every sent status is in the table; sizes, strings and comments are not statuses.
void handlers()
{
  send_json(req, 200, out);
  send_trial(req, 202);
  send_error(req, 404, "no such route (HTTP 500)");
  fail(req, buffer_of(256), 300 + 1); // send_error(req, 501, ...)
  finish(x, sizeof(char[418]));
}
