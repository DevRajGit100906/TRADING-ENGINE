"""Step 7 - connect the Kite Ticker in full mode and watch one order book.

A diagnostic, not a component. Delete it and nothing breaks. It exists to
prove four things in thirty seconds, before you build anything that depends
on them:

  1. the access token works on the WEBSOCKET, not only on REST
  2. "full" mode really does carry 5 levels of depth on each side
  3. the tokens in universe.yaml point at the stocks you think they do
  4. ticks keep arriving, and at roughly what rate

It collects nothing and writes nothing. Everything it prints is thrown away.

    python -m trading.tick_probe
    python -m trading.tick_probe --symbol SBIN --seconds 30
"""
from __future__ import annotations
import argparse
import sys
import time
from datetime import datetime, timedelta, timezone
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from trading.kite_client import get_ticker
from trading.universe import load_universe
IST = timezone(timedelta(hours=5, minutes=30))
QUIET_WARNING_AFTER = 15.0
def fmt_price(value) -> str:
    """Right-align a price, or a dash when the level is empty."""
    return "        -" if value is None else f"{value:>9.2f}"
def fmt_qty(value) -> str:
    return "         -" if value is None else f"{value:>10,d}"
def render(symbol: str, tick: dict) -> str:
    """One frame of the order book, as a text ladder."""
    stamp = tick.get("exchange_timestamp") or datetime.now(IST)
    ltp = tick.get("last_price")
    volume = tick.get("volume_traded")
    change = tick.get("change")
    head = f"  {symbol}   {stamp:%H:%M:%S}"
    line2 = f"  LTP {ltp:,.2f}" if ltp is not None else "  LTP -"
    if change is not None:
        line2 += f"   chg {change:+.2f}%"
    if volume is not None:
        line2 += f"   vol {volume:,}"
    out = ["", head, line2, "  " + "-" * 44]
    depth = tick.get("depth")
    if not depth:
        out.append("  (no depth - this is an index, not a stock)")
        return "\n".join(out)
    # Kite pads unused levels with price 0.0. That is absence, not an
    # order, so it must not be drawn as a rung on the ladder.
    bids = [l for l in (depth.get("buy") or []) if l.get("price")]
    asks = [l for l in (depth.get("sell") or []) if l.get("price")]
    if not bids and not asks:
        out.append("  (book is empty - market closed, or nothing resting)")
        return "\n".join(out)
    if not asks:
        out.append("  (no asks resting)")
    for level in reversed(asks[:5]):
        out.append(
            f"  ASK {fmt_price(level.get('price'))}"
            f" {fmt_qty(level.get('quantity'))}"
            f"  ({level.get('orders', 0):>3} orders)"
        )
    best_ask = asks[0]["price"] if asks else None
    best_bid = bids[0]["price"] if bids else None
    if best_ask is not None and best_bid is not None:
        spread = best_ask - best_bid
        out.append(f"  {'-' * 14} spread {spread:.2f} {'-' * 14}")
    else:
        out.append("  " + "-" * 44)
    if not bids:
        out.append("  (no bids resting)")
    for level in bids[:5]:
        out.append(
            f"  BID {fmt_price(level.get('price'))}"
            f" {fmt_qty(level.get('quantity'))}"
            f"  ({level.get('orders', 0):>3} orders)"
        )
    return "\n".join(out)
def main() -> None:
    parser = argparse.ArgumentParser(description="Print live depth for one symbol.")
    parser.add_argument("--symbol", default="INFY", help="which symbol to display")
    parser.add_argument("--seconds", type=float, default=0, help="stop after N seconds (0 = forever)")
    parser.add_argument("--every", type=float, default=1.0, help="seconds between printed frames")
    args = parser.parse_args()
    universe = load_universe()
    watch_token = universe.token_for(args.symbol)
    tokens = universe.all_tokens
    state = {"ticks": 0, "last_print": 0.0, "connected": False}
    def on_ticks(ws, ticks):
        state["ticks"] += len(ticks)
        now = time.monotonic()
        if now - state["last_print"] < args.every:
            return
        for tick in ticks:
            if tick.get("instrument_token") == watch_token:
                state["last_print"] = now
                print(render(args.symbol, tick), flush=True)
                break
    def on_connect(ws, response):
        state["connected"] = True
        ws.subscribe(tokens)
        ws.set_mode(ws.MODE_FULL, tokens)
        print(
            f"Connected. Subscribed to {len(tokens)} instruments in FULL mode.\n"
            f"Watching {args.symbol} (token {watch_token}). Ctrl-C to stop.",
            flush=True,
        )
    def on_close(ws, code, reason):
        print(f"\nSocket closed: {code} {reason}", flush=True)
    def on_error(ws, code, reason):
        print(f"\nSocket error: {code} {reason}", file=sys.stderr, flush=True)
    kws = get_ticker()
    kws.on_ticks = on_ticks
    kws.on_connect = on_connect
    kws.on_close = on_close
    kws.on_error = on_error
    print("Connecting to the Kite WebSocket...", flush=True)
    kws.connect(threaded=True)
    started = time.monotonic()
    warned = False
    try:
        while True:
            time.sleep(0.5)
            elapsed = time.monotonic() - started
            if args.seconds and elapsed >= args.seconds:
                break
            if (
                not warned
                and elapsed > QUIET_WARNING_AFTER
                and state["ticks"] == 0
                and state["connected"]
            ):
                warned = True
                now = datetime.now(IST)
                print(
                    f"\nConnected, but no ticks in {QUIET_WARNING_AFTER:.0f}s."
                    f"\nIt is {now:%H:%M} IST on a {now:%A}."
                    "\nThe market trades 09:15-15:30 IST, Monday to Friday."
                    "\nIf it is a trading day and you still see nothing, check that"
                    " your Kite Connect subscription is the paid Connect plan.",
                    flush=True,
                )
    except KeyboardInterrupt:
        print("\nStopping.", flush=True)
    finally:
        try:
            kws.close()
        except Exception:
            pass
    print(f"Received {state['ticks']:,} ticks in total.", flush=True)
if __name__ == "__main__":
    main()
