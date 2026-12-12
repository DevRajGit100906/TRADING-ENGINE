"""
Step 5 (shared) - the single front door to Zerodha for every other script.
Nothing else in the project reads .env or touches the token file. That matters
for two reasons: every script fails with the same clear message when you are
not logged in, and when Zerodha changes something there is exactly one file to
edit.
"""
from __future__ import annotations
import json
import os
from datetime import datetime, timedelta, timezone
from pathlib import Path
from dotenv import load_dotenv
from kiteconnect import KiteConnect, KiteTicker
IST = timezone(timedelta(hours=5, minutes=30))
ROOT = Path(__file__).resolve().parents[1]
TOKEN_PATH = ROOT / "secrets" / "kite_token.json"
LOGIN_HINT = (
    "Log in first:\n"
    "    uvicorn server.auth_server:app --port 8000\n"
    "then open http://127.0.0.1:8000/ in a browser."
)
def to_ist(value):
    """
    Convert a datetime from kiteconnect into a tz-aware IST datetime.
    kiteconnect builds tick timestamps with datetime.fromtimestamp(epoch) and
    no timezone argument, so Python renders the epoch in the SYSTEM timezone
    and hands back a naive datetime. WSL runs on UTC, so those naive values
    are UTC wall-clock, NOT IST - stamping IST onto them directly would shift
    every timestamp 5h30m into the past.
    Calling .astimezone() on a naive datetime attaches whatever the local
    offset actually is, so this stays correct even if the clock is changed.
    """
    if value is None:
        return None
    if value.tzinfo is None:
        value = value.astimezone()
    return value.astimezone(IST)
def load_credentials() -> tuple[str, str]:
    """Read the API key and secret out of .env."""
    load_dotenv(ROOT / ".env")
    key = os.getenv("KITE_API_KEY")
    secret = os.getenv("KITE_API_SECRET")
    if not key or not secret:
        raise SystemExit(
            "KITE_API_KEY / KITE_API_SECRET are missing.\n"
            "Create a .env file in the project root containing:\n"
            "    KITE_API_KEY=your_api_key\n"
            "    KITE_API_SECRET=your_api_secret"
        )
    return key, secret
def token_expiry(saved_at: datetime) -> datetime:
    """
    Kite access tokens die at 06:00 IST the morning after they were issued.
    That is a regulatory rule, not a setting - you log in again every trading day.
    """
    morning_after = saved_at.astimezone(IST) + timedelta(days=1)
    return morning_after.replace(hour=6, minute=0, second=0, microsecond=0)
def load_access_token() -> str:
    """Return the saved access token, or exit explaining how to get one."""
    if not TOKEN_PATH.exists():
        raise SystemExit(f"No access token at {TOKEN_PATH}.\n{LOGIN_HINT}")
    data = json.loads(TOKEN_PATH.read_text())
    saved_at = datetime.fromisoformat(data["saved_at"])
    if saved_at.tzinfo is None:
        saved_at = saved_at.replace(tzinfo=IST)
    expiry = token_expiry(saved_at)
    if datetime.now(IST) >= expiry:
        raise SystemExit(f"Access token expired at {expiry:%Y-%m-%d %H:%M} IST.\n{LOGIN_HINT}")
    return data["access_token"]
def get_kite() -> KiteConnect:
    """A ready-to-use REST client: instrument lists, historical candles, orders."""
    key, _ = load_credentials()
    kite = KiteConnect(api_key=key)
    kite.set_access_token(load_access_token())
    return kite
def get_ticker() -> KiteTicker:
    """
    A WebSocket client for the live price stream.
    KiteConnect speaks HTTP: you ask, it answers. KiteTicker speaks WebSocket:
    it pushes at you. Different objects, same two values.
    """
    key, _ = load_credentials()
    return KiteTicker(key, load_access_token())