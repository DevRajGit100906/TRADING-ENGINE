"""
Step 8 - record every tick to disk, one Parquet file per symbol per day.
    data/ticks/2026-12-10/INFY.parquet
This is the only thing in the project that captures data you can never get
back. Historical candles can be re-downloaded any time; order book depth
cannot. Kite does not sell you yesterday's book. If the recorder was not
running, that day is gone.
What it captures, per tick: the last traded price, the day's running totals,
and the full 5-level depth ladder on both sides - about one snapshot per
second per instrument. Note "snapshot": this is a SAMPLE of the book, not the
stream of individual orders that produced it. You cannot reconstruct the exact
order flow from it, and that distinction matters when you replay it on Day 6.
    python -m trading.recorder
    python -m trading.recorder --flush 30 --until 15:30
"""
from __future__ import annotations
import argparse
import os
import signal
import sys
import threading
import time
from datetime import datetime, time as dtime, timedelta, timezone
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
import pandas as pd
from twisted.internet import reactor
from trading.kite_client import get_ticker, to_ist
from trading.universe import load_universe, safe_name
IST = timezone(timedelta(hours=5, minutes=30))
DEPTH_LEVELS = 5
TIME_COLUMNS = ("received_at", "exchange_timestamp", "last_trade_time")
def live_level(levels, i):
    """
    Return depth level i, or an empty dict if that level holds no order.
    Kite ALWAYS sends exactly 5 levels per side and pads unused ones with
    price 0.0 / quantity 0 / orders 0. Storing those zeros verbatim would be a
    lie: a price of zero is not a resting order, and any model reading it as
    one will believe the stock traded at nothing.
    """
    if i >= len(levels):
        return {}
    level = levels[i] or {}
    if not level.get("price") and not level.get("quantity"):
        return {}
    return level
def flatten(tick: dict, symbol: str, received_at: datetime) -> dict:
    """
    Turn one nested tick dict into one flat row.
    Parquet is columnar - it wants a rectangle, not a tree. So the depth ladder
    becomes 30 columns: price/quantity/orders x 5 levels x 2 sides. Empty
    levels stay None rather than 0, because "no order here" and "an order for
    zero shares" are different facts and you will care about that when you
    rebuild the book.
    """
    row: dict = {
        "received_at": received_at,
        "exchange_timestamp": to_ist(tick.get("exchange_timestamp")),
        "last_trade_time": to_ist(tick.get("last_trade_time")),
        "symbol": symbol,
        "instrument_token": tick.get("instrument_token"),
        "last_price": tick.get("last_price"),
        "last_traded_quantity": tick.get("last_traded_quantity"),
        "average_traded_price": tick.get("average_traded_price"),
        "volume_traded": tick.get("volume_traded"),
        "total_buy_quantity": tick.get("total_buy_quantity"),
        "total_sell_quantity": tick.get("total_sell_quantity"),
    }
    ohlc = tick.get("ohlc") or {}
    row["day_open"] = ohlc.get("open")
    row["day_high"] = ohlc.get("high")
    row["day_low"] = ohlc.get("low")
    row["prev_close"] = ohlc.get("close")
    depth = tick.get("depth") or {}
    for api_side, prefix in (("buy", "bid"), ("sell", "ask")):
        levels = depth.get(api_side) or []
        for i in range(DEPTH_LEVELS):
            level = live_level(levels, i)
            row[f"{prefix}_price_{i}"] = level.get("price")
            row[f"{prefix}_qty_{i}"] = level.get("quantity")
            row[f"{prefix}_orders_{i}"] = level.get("orders")
    return row
def enforce_schema(df):
    """
    Pin the depth and time columns to fixed dtypes before writing.
    If a level is empty for an entire session - common for the deeper rungs of
    a quiet stock - the column arrives as all-None and pandas types it as
    `object`. Parquet then records it as a null column, and concatenating that
    file with a normal day raises a schema mismatch. Pinning the types here
    means every daily file has the same shape, forever.
    The time columns need it too: an index such as NIFTY 50 never has a
    last_trade_time, so that column is always all-None.
    """
    for col in TIME_COLUMNS:
        df[col] = pd.to_datetime(df[col], utc=True).dt.tz_convert(IST).dt.as_unit("us")
    for i in range(DEPTH_LEVELS):
        for prefix in ("bid", "ask"):
            df[f"{prefix}_price_{i}"] = df[f"{prefix}_price_{i}"].astype("float64")
            df[f"{prefix}_qty_{i}"] = df[f"{prefix}_qty_{i}"].astype("Int64")
            df[f"{prefix}_orders_{i}"] = df[f"{prefix}_orders_{i}"].astype("Int64")
    return df
def load_existing(outdir: Path, symbols) -> dict[str, pd.DataFrame]:
    """
    Read back what an earlier run already saved today.
    flush() rewrites whole files, so without this a restart would replace the
    morning's ticks with only the new ones.
    """
    frames: dict[str, pd.DataFrame] = {}
    for symbol in symbols:
        path = outdir / f"{safe_name(symbol)}.parquet"
        if not path.exists():
            continue
        try:
            df = enforce_schema(pd.read_parquet(path))
        except Exception as exc:
            # Keep the bad file for inspection, but do not stop recording over it.
            aside = path.with_name(f"{path.name}.unreadable-{datetime.now(IST):%H%M%S}")
            os.replace(path, aside)
            print(f"Could not read {path.name} ({exc}); moved to {aside.name}",
                  file=sys.stderr, flush=True)
            continue
        frames[symbol] = df
    return frames
def write_atomic(df: pd.DataFrame, path: Path) -> None:
    """
    Write to a temp file, then rename over the target.
    A rename within one filesystem is atomic, so a crash mid-write leaves the
    previous good file untouched instead of a half-written one. This matters
    more for Parquet than for most formats: Parquet keeps its index at the END
    of the file, so a truncated Parquet is not merely incomplete - it is
    unreadable.
    """
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    df.to_parquet(tmp, index=False, compression="snappy")
    os.replace(tmp, path)
def parse_until(value: str) -> dtime:
    """Parse "15:30" into a time object, with a usable error for anything else."""
    try:
        hh, mm = value.split(":")
        return dtime(int(hh), int(mm))
    except Exception:
        raise SystemExit(f"--until wants HH:MM in IST, got {value!r}")
def main() -> None:
    parser = argparse.ArgumentParser(description="Record live ticks to Parquet.")
    parser.add_argument("--flush", type=float, default=60.0, help="seconds between writes")
    parser.add_argument("--until", default="15:30", help="stop time, HH:MM IST")
    parser.add_argument("--outdir", default=None, help="override data/ticks (mostly for testing)")
    parser.add_argument("--stall-after", type=float, default=15.0,
                        help="reconnect after this many seconds with nothing received")
    args = parser.parse_args()
    stop_at = parse_until(args.until)
    universe = load_universe()
    tokens = universe.all_tokens
    session_date = datetime.now(IST).date()
    base = Path(args.outdir) if args.outdir else ROOT / "data" / "ticks"
    outdir = base / session_date.isoformat()
    outdir.mkdir(parents=True, exist_ok=True)
    buffers: dict[str, list[dict]] = {}
    frames = load_existing(outdir, [universe.symbol_for(token) for token in tokens])
    loaded = sum(len(frame) for frame in frames.values())
    if loaded:
        print(f"Continuing today's files: {loaded:,} rows already saved.", flush=True)
    lock = threading.Lock()
    counters = {"ticks": 0, "written": loaded, "flushes": 0}
    last_heard = [time.monotonic()]
    connected_before = [False]
    def on_message(ws, payload, is_binary):
        last_heard[0] = time.monotonic()
    def on_ticks(ws, ticks):
        received_at = datetime.now(IST)
        rows_by_symbol: dict[str, list[dict]] = {}
        for tick in ticks:
            symbol = universe.symbol_for(tick.get("instrument_token"))
            rows_by_symbol.setdefault(symbol, []).append(flatten(tick, symbol, received_at))
        with lock:
            counters["ticks"] += len(ticks)
            for symbol, rows in rows_by_symbol.items():
                buffers.setdefault(symbol, []).extend(rows)
    def on_connect(ws, response):
        ws.subscribe(tokens)
        ws.set_mode(ws.MODE_FULL, tokens)
        last_heard[0] = time.monotonic()
        if connected_before[0]:
            print(f"[{datetime.now(IST):%H:%M:%S}] Reconnected.", flush=True)
            return
        connected_before[0] = True
        print(
            f"Recording {len(tokens)} instruments in FULL mode.\n"
            f"  -> {outdir}\n"
            f"  flushing every {args.flush:.0f}s, stopping at {args.until} IST.",
            flush=True,
        )
    def on_close(ws, code, reason):
        print(f"Socket closed: {code} {reason}", flush=True)
    def on_error(ws, code, reason):
        print(f"Socket error: {code} {reason}", file=sys.stderr, flush=True)
    def flush() -> None:
        """
        Rewrite each symbol's file with everything seen so far today.
        A full rewrite rather than a true append, deliberately. A day of ticks
        for one stock is a couple of megabytes, so rewriting costs nothing, and
        it means the file on disk is ALWAYS a complete, valid Parquet. A real
        append would be faster and would leave you with a corrupt file the
        moment the process died.
        """
        with lock:
            batch = dict(buffers)
            buffers.clear()
        fresh = sum(len(rows) for rows in batch.values())
        if not fresh:
            return
        for symbol, rows in batch.items():
            if not rows:
                continue
            new_rows = enforce_schema(pd.DataFrame(rows))
            frames[symbol] = (
                pd.concat([frames[symbol], new_rows], ignore_index=True)
                if symbol in frames
                else new_rows
            )
            write_atomic(frames[symbol], outdir / f"{safe_name(symbol)}.parquet")
        total = sum(len(frame) for frame in frames.values())
        counters["written"] = total
        counters["flushes"] += 1
        now = datetime.now(IST)
        print(
            f"[{now:%H:%M:%S}] flush #{counters['flushes']}: "
            f"{total:,} rows across {len(frames)} files (+{fresh:,} new)",
            flush=True,
        )
    kws = get_ticker()
    kws.reconnect_max_tries = 100_000
    kws.reconnect_max_delay = 10
    kws.on_ticks = on_ticks
    kws.on_message = on_message
    kws.on_connect = on_connect
    kws.on_close = on_close
    kws.on_error = on_error
    stopping = threading.Event()
    def handle_signal(signum, frame):
        stopping.set()
    signal.signal(signal.SIGINT, handle_signal)
    signal.signal(signal.SIGTERM, handle_signal)
    print("Connecting to the Kite WebSocket...", flush=True)
    kws.connect(threaded=True)
    def reconnect_if_stalled() -> None:
        """
        Drop a connection that has gone silent; the library then reconnects.
        kiteconnect has its own dead-connection check, but it waits for a first
        pong and never sends the ping that would cause one, so it never fires.
        """
        silent = time.monotonic() - last_heard[0]
        if silent < args.stall_after or not kws.is_connected():
            return
        print(f"[{datetime.now(IST):%H:%M:%S}] Nothing received for {silent:.0f}s. "
              "Reconnecting...", flush=True)
        last_heard[0] = time.monotonic()
        reactor.callFromThread(kws.ws.dropConnection, abort=True)
    next_flush = time.monotonic() + args.flush
    reason = "interrupted"
    try:
        while not stopping.is_set():
            time.sleep(0.5)
            now = datetime.now(IST)
            if now.date() == session_date and now.time() >= stop_at:
                reason = f"reached {args.until} IST"
                break
            reconnect_if_stalled()
            if time.monotonic() >= next_flush:
                flush()
                next_flush = time.monotonic() + args.flush
    finally:
        print(f"\nStopping ({reason}). Final flush...", flush=True)
        flush()
        try:
            kws.close()
        except Exception:
            pass
    print(
        f"Done. {counters['ticks']:,} ticks received, "
        f"{counters['written']:,} rows on disk in {outdir}",
        flush=True,
    )
if __name__ == "__main__":
    main()