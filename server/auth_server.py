"""
Step 5 - the Kite login flow, as a web server that runs for about 30 seconds.
The whole point of this file is that YOUR PASSWORD NEVER TOUCHES YOUR CODE.
You type it on Zerodha's own site. Zerodha then hands your browser a short-lived
"request token", and this server trades that token - plus the api_secret, which
never leaves your machine - for an "access token" that is good until 06:00 IST tomorrow.
    you -> GET  /                 -> redirect to kite.zerodha.com
    you -> (log in on Zerodha, password + 2FA, on THEIR page)
    Zerodha -> GET /auth/callback?request_token=xxx&status=success
            -> server exchanges xxx + api_secret for an access token
            -> secrets/kite_token.json, chmod 0600
Why two tokens instead of one: the request token travels back through your
BROWSER, so it is visible in the URL bar, in history, and in any proxy log. It
is therefore made deliberately useless on its own - single-use, short-lived,
and worthless without the secret. Only the server-side exchange produces
something valuable. That is the entire security design.
    uvicorn server.auth_server:app --port 8000
"""
from __future__ import annotations
import json
import os
from datetime import datetime, timedelta, timezone
from pathlib import Path
from dotenv import load_dotenv
from fastapi import FastAPI
from fastapi.responses import HTMLResponse, RedirectResponse
from kiteconnect import KiteConnect
IST = timezone(timedelta(hours=5, minutes=30))
ROOT = Path(__file__).resolve().parents[1]
TOKEN_PATH = ROOT / "secrets" / "kite_token.json"
load_dotenv(ROOT / ".env")
API_KEY = os.getenv("KITE_API_KEY")
API_SECRET = os.getenv("KITE_API_SECRET")
if not API_KEY or not API_SECRET:
    raise SystemExit(
        "KITE_API_KEY / KITE_API_SECRET are missing.\n"
        "Create a .env file in the project root containing:\n"
        "    KITE_API_KEY=your_api_key\n"
        "    KITE_API_SECRET=your_api_secret"
    )
app = FastAPI(title="Kite login")
kite = KiteConnect(api_key=API_KEY)
def _page(title: str, body: str) -> HTMLResponse:
    """
    Wrap a fragment in a readable HTML page.
    The leading underscore is Python's convention for "internal, not part of
    the public surface". It is not enforced; it is a message to the reader.
    """
    return HTMLResponse(
        f"<html><body style='font-family:system-ui;max-width:40em;margin:4em auto'>"
        f"<h1>{title}</h1>{body}</body></html>"
    )
@app.get("/")
def start_login() -> RedirectResponse:
    """Bounce the browser to Zerodha's login page."""
    return RedirectResponse(kite.login_url())
@app.get("/auth/callback")
def callback(request_token: str = "", status: str = "") -> HTMLResponse:
    """
    Zerodha sends the browser here after a login attempt.
    FastAPI reads both parameters straight out of the query string by name and
    checks their types - that is what the annotations are for. The "" defaults
    mean a malformed callback renders an error page instead of a 422.
    """
    if status and status != "success":
        return _page("Login failed", f"<p>Zerodha reported status <code>{status}</code>.</p>")
    if not request_token:
        return _page(
            "No request token",
            "<p>Zerodha did not send a request token. Start again at <a href='/'>/</a>.</p>",
        )
    try:
        session = kite.generate_session(request_token, api_secret=API_SECRET)
    except Exception as exc:
        return _page("Token exchange failed", f"<p><code>{exc}</code></p>")
    TOKEN_PATH.parent.mkdir(parents=True, exist_ok=True)
    payload = {
        "access_token": session["access_token"],
        "public_token": session.get("public_token"),
        "user_id": session.get("user_id"),
        "saved_at": datetime.now(IST).isoformat(timespec="seconds"),
    }
    TOKEN_PATH.write_text(json.dumps(payload, indent=2))
    TOKEN_PATH.chmod(0o600)
    expires = (datetime.now(IST) + timedelta(days=1)).replace(
        hour=6, minute=0, second=0, microsecond=0
    )
    return _page(
        "Logged in",
        f"<p>Access token saved to <code>secrets/kite_token.json</code>.</p>"
        f"<p>It expires at <strong>{expires:%Y-%m-%d %H:%M} IST</strong>.</p>"
        f"<p>You can close this tab and stop the server.</p>",
    )