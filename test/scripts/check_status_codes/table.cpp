// Fixture table of the check_status_codes self-test.
static constexpr struct
{
  int code;
  const char *text;
} kLines[] = {
    {200, "200 OK"},
    {202, "202 Accepted"},
    {404, "404 Not Found"},
};
