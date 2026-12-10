"""Step 6 - turn 11 ticker symbols into the numbers the rest of the system uses.

Run once. Its OUTPUT, configs/universe.yaml, is the thing that matters: the
script itself is disposable, the file it writes is a dependency of nearly
everything that follows.

Why it is needed at all: the WebSocket does not speak in names. You subscribe
with instrument_token - an integer - and ticks come back tagged with that same
integer. So somebody has to look the numbers up once and write them down.

    python -m trading.build_universe
"""
from __future__ import annotations
import sys
from pathlib import Path
import yaml
ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from trading.kite_client import get_kite
OUT = ROOT / "configs" / "universe.yaml"
STOCKS = [
    "RELIANCE",
    "HDFCBANK",
    "ICICIBANK",
    "INFY",
    "TCS",
    "SBIN",
    "ITC",
    "LT",
    "BHARTIARTL",
    "AXISBANK",
]
INDEX = "NIFTY 50"
def main() -> None:
    kite = get_kite()
    print("Downloading the NSE instrument list...")
    instruments = kite.instruments("NSE")
    print(f"  {len(instruments):,} instruments returned")
    found: dict[str, dict] = {}
    for row in instruments:
        symbol = row["tradingsymbol"]
        if symbol in STOCKS and row["instrument_type"] == "EQ" and row["segment"] == "NSE":
            found[symbol] = row
        elif symbol == INDEX and row["segment"] == "INDICES":
            found[symbol] = row
    missing = [s for s in STOCKS if s not in found]
    if missing:
        raise SystemExit(f"Not found on NSE: {', '.join(missing)}")
    universe: dict = {
        "exchange": "NSE",
        "stocks": [
            {
                "symbol": s,
                "instrument_token": int(found[s]["instrument_token"]),
                "tick_size": float(found[s]["tick_size"]),
                "lot_size": int(found[s]["lot_size"]),
            }
            for s in STOCKS
        ],
    }
    if INDEX in found:
        universe["index"] = {
            "symbol": INDEX,
            "instrument_token": int(found[INDEX]["instrument_token"]),
        }
    else:
        print(f"  warning: '{INDEX}' not found - add it by hand before the historical download")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    with OUT.open("w") as fh:
        yaml.safe_dump(universe, fh, sort_keys=False)
    print(f"\nWrote {OUT.relative_to(ROOT)}\n")
    for entry in universe["stocks"]:
        print(f"  {entry['symbol']:<12} token={entry['instrument_token']:<10} tick={entry['tick_size']}")
    if "index" in universe:
        print(f"  {universe['index']['symbol']:<12} token={universe['index']['instrument_token']}")
if __name__ == "__main__":
    main()
