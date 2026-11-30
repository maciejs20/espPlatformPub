// Fixture: 201 and 418 are sent without a status line.
void handlers()
{
  send_json(req, 200, out);
  send_json(req,
            201, out);
  status_line(418);
}
