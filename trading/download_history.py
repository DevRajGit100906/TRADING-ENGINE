"""Step 9 - pull a year of minute candles for the universe.

    data/candles/INFY/2026-11.parquet

One file per symbol per month. Months are a good unit: small enough to load
one while debugging, big enough that a year is 13 files and not 250.

A candle is a SUMMARY of a minute - first, highest, lowest and last price,
plus total volume. It carries no order book and no individual trades. This is
what the alpha model trains on; it is not something the matching engine can
consume, because an engine needs orders and a candle has none.

Three constraints shape this script, all from Kite:
  1. roughly 3 requests per second on the historical API
  2. minute data must be requested in short date ranges - 30 days here
  3. the pre-open auction (09:00-09:15) comes back too, and must be dropped

    python -m trading.download_history
    python -m trading.download_history --symbols INFY,TCS --years 2 --force
"""
from __future__ import annotations
import argparse
import sys
import time
from datetime import date, datetime, time as dtime, timedelta, timezone
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
import pandas as pd
from trading.kite_client import get_kite
from trading.universe import load_universe, safe_name
IST = timezone(timedelta(hours=5, minutes=30))
WINDOW_DAYS = 30
SLEEP_BETWEEN_CALLS = 0.4
MAX_ATTEMPTS = 3
SESSION_OPEN = dtime(9, 15)
SESSION_CLOSE = dtime(15, 30)
def month_key(d: date) -> str:
    """2026-11. Zero-padded so the strings sort in the same order as the dates."""
    return f"{d.year:04d}-{d.month:02d}"
def months_between(start: date, end: date) -> list[str]:
    """Every month key from start to end, inclusive of both."""
    out, year, month = [], start.year, start.month
    while (year, month) <= (end.year, end.month):
        out.append(f"{year:04d}-{month:02d}")
        month += 1
        if month == 13:
            year, month = year + 1, 1
    return out
def month_start(key: str) -> date:
    """The inverse of month_key: 2026-11 -> date(2026, 11, 1)."""
    year, month = key.split("-")
    return date(int(year), int(month), 1)
def fetch_window(kite, token: int, start: date, end: date) -> list[dict]:
    """One historical_data call, with a short retry for transient failures."""
    for attempt in range(1, MAX_ATTEMPTS + 1):
        try:
            return kite.historical_data(token, start, end, "minute")
        except Exception as exc:
            if attempt == MAX_ATTEMPTS:
                raise
            backoff = 2 ** attempt
            print(f"      retry {attempt}/{MAX_ATTEMPTS - 1} after {exc} (waiting {backoff}s)", flush=True)
            time.sleep(backoff)
    return []
def in_session(stamp) -> bool:
    """Keep 09:15 up to but NOT including 15:30.

    A minute candle is stamped at the minute it OPENS, so 15:29 is the last
    real one. Anything before 09:15 is the pre-open call auction - not
    continuous trading, and it would poison any model that assumes a normal
    order book.
    """
    t = stamp.time()
    return SESSION_OPEN <= t < SESSION_CLOSE
def download_symbol(kite, symbol: str, token: int, start: date, end: date,
                    outroot: Path, force: bool) -> tuple[int, int]:
    """Fetch and write one symbol. Returns (requests made, rows written)."""
    folder = outroot / safe_name(symbol)
    wanted = months_between(start, end)
    current = month_key(end)
    if force:
        missing = wanted
    else:
        missing = [
            m for m in wanted
            if m == current or not (folder / f"{m}.parquet").exists()
        ]
    if not missing:
        print(f"  {symbol:<12} up to date, skipping")
        return 0, 0
    fetch_from = max(start, month_start(missing[0]))
    print(f"  {symbol:<12} {len(missing)} month(s) to fetch, from {fetch_from.isoformat()}")
    candles: list[dict] = []
    requests = 0
    cursor = fetch_from
    while cursor <= end:
        window_end = min(cursor + timedelta(days=WINDOW_DAYS - 1), end)
        batch = fetch_window(kite, token, cursor, window_end)
        requests += 1
        candles.extend(batch)
        cursor = window_end + timedelta(days=1)
        time.sleep(SLEEP_BETWEEN_CALLS)
    if not candles:
        print(f"  {symbol:<12} no candles returned")
        return requests, 0
    df = pd.DataFrame(candles)
    df = df[df["date"].map(in_session)]
    df = df.drop_duplicates(subset="date").sort_values("date").reset_index(drop=True)
    df.insert(1, "symbol", symbol)
    written = 0
    folder.mkdir(parents=True, exist_ok=True)
    for key, chunk in df.groupby(df["date"].map(lambda d: month_key(d.date()))):
        path = folder / f"{key}.parquet"
        tmp = path.with_name(path.name + ".tmp")
        chunk.reset_index(drop=True).to_parquet(tmp, index=False, compression="snappy")
        tmp.replace(path)
        written += len(chunk)
    print(
        f"  {symbol:<12} {requests} request(s) -> {written:,} candles "
        f"in {len(df.groupby(df['date'].map(lambda d: month_key(d.date()))))} file(s)"
    )
    return requests, written
def main() -> None:
    parser = argparse.ArgumentParser(description="Download minute candles.")
    parser.add_argument("--years", type=float, default=1.0, help="how far back to go")
    parser.add_argument("--symbols", default=None, help="comma-separated subset")
    parser.add_argument("--force", action="store_true", help="re-fetch existing months")
    parser.add_argument("--outdir", default=None, help="override data/candles")
    args = parser.parse_args()
    universe = load_universe()
    if args.symbols:
        names = [s.strip() for s in args.symbols.split(",") if s.strip()]
    else:
        names = universe.all_symbols
    end = datetime.now(IST).date()
    start = end - timedelta(days=int(round(365 * args.years)))
    outroot = Path(args.outdir) if args.outdir else ROOT / "data" / "candles"
    print(
        f"Minute candles for {len(names)} instruments\n"
        f"  {start.isoformat()} -> {end.isoformat()}  ({args.years:g} year(s))\n"
        f"  into {outroot}\n"
    )
    kite = get_kite()
    began = time.monotonic()
    total_requests = total_rows = 0
    for symbol in names:
        token = universe.token_for(symbol)
        try:
            requests, rows = download_symbol(kite, symbol, token, start, end, outroot, args.force)
        except KeyboardInterrupt:
            print("\nInterrupted. Finished symbols are already on disk.")
            raise SystemExit(130)
        except Exception as exc:
            print(f"  {symbol:<12} FAILED: {exc}", file=sys.stderr, flush=True)
            continue
        total_requests += requests
        total_rows += rows
    mins, secs = divmod(time.monotonic() - began, 60)
    print(f"\nDone in {int(mins)}m{int(secs):02d}s. {total_requests} API requests, {total_rows:,} candles written.")
if __name__ == "__main__":
    main()
