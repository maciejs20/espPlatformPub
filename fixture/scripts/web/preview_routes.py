# The fixture's routes of the preview server (scripts/web/web_preview.py, docs/contract.md "Product data of the
# scripts"): the shortest module a product supplies.  Every route function returns True when it answered.

# GET route -> fixture file name.
# Names of the two fields of GET /api/auth: password set, logged in (the names of the web-auth rule).
AUTH_FIELDS = ("passwordSet", "loggedIn")
GET_FIXTURES = {"/health/live": "memory.json", "/api/notify": "notify.json",
                "/api/notify/catalog": "notify_catalog.json"}
# Answers of the notifier's POST routes (docs/contract.md §31): settings saved, test queued as log entry 3 of
# notify.json (already final), connection check passed.
NOTIFY_POSTS = {
    "/api/settings/notify": {"ok": True, "message": "Zapisano ustawienia powiadomień."},
    "/api/notify/test": {"ok": True, "message": "Wysłano powiadomienie: Test Fixture", "id": 3},
    "/api/notify/check": {"ok": True, "detail": "konto testowe, 100 SMS"},
}
# POST routes that need no login.
POST_OPEN = ()


def init_state(server):
    """Extra state of the mock server: none."""


def adjust_status(server, data):
    """Test changes of /api/status: none."""


def get_route(h, path, query):
    """The fixture has no GET route beyond GET_FIXTURES."""
    return False


def post_route(h, path, body):
    """The notifier's POST routes (NOTIFY_POSTS); nothing is stored."""
    if path not in NOTIFY_POSTS:
        return False
    h.reply_json(200, NOTIFY_POSTS[path])
    return True


def put_route(h, path, body):
    """The fixture has no PUT route of its own."""
    return False
