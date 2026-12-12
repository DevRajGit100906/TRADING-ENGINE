"""
Shared - read configs/universe.yaml and answer the two questions every script asks.
Ticks arrive tagged with instrument_token, a NUMBER. Every data script needs
the same two lookups: which tokens do I subscribe to, and which symbol does
this number belong to. Putting that in one place means the probe, the recorder
and the downloader can never disagree about what 408065 means.
"""
from __future__ import annotations
from pathlib import Path
import yaml
ROOT = Path(__file__).resolve().parents[1]
UNIVERSE_PATH = ROOT / "configs" / "universe.yaml"
HINT = "Build it first:\n    python -m trading.build_universe"
def safe_name(symbol: str) -> str:
    """
    Turn a trading symbol into something usable as a filename.
    'NIFTY 50' has a space in it, which makes for miserable shell paths.
    """
    return symbol.replace(" ", "").replace("/", "-")
class Universe:
    """A thin wrapper over the parsed YAML, so callers never index raw dicts."""
    def __init__(self, data: dict) -> None:
        self.exchange: str = data["exchange"]
        self.stocks: list[dict] = data["stocks"]
        self.index: dict | None = data.get("index")
        self._by_token: dict[int, str] = {}
        self._by_symbol: dict[str, dict] = {}
        for row in self.stocks:
            token = int(row["instrument_token"])
            self._by_token[token] = row["symbol"]
            self._by_symbol[row["symbol"]] = row
        if self.index:
            token = int(self.index["instrument_token"])
            self._by_token[token] = self.index["symbol"]
            self._by_symbol[self.index["symbol"]] = self.index
    @property
    def symbols(self) -> list[str]:
        """The 10 stocks, in the order the config lists them."""
        return [row["symbol"] for row in self.stocks]
    @property
    def all_symbols(self) -> list[str]:
        """The 10 stocks plus the index, when one is configured."""
        out = self.symbols
        return out + [self.index["symbol"]] if self.index else out
    @property
    def stock_tokens(self) -> list[int]:
        """Tradable instruments only - what you would send orders for."""
        return [int(row["instrument_token"]) for row in self.stocks]
    @property
    def all_tokens(self) -> list[int]:
        """What to subscribe to: you want the index on screen even though you never trade it."""
        out = self.stock_tokens
        if self.index:
            out = out + [int(self.index["instrument_token"])]
        return out
    def symbol_for(self, token: int) -> str:
        """Decode an incoming tick. Never raises - an unexpected token must not kill the recorder."""
        return self._by_token.get(int(token), f"UNKNOWN_{token}")
    def token_for(self, symbol: str) -> int:
        """Encode an outgoing subscription. DOES raise - a typo here is a bug, not data."""
        if symbol not in self._by_symbol:
            raise SystemExit(
                f"{symbol!r} is not in the universe. Known: "
                + ", ".join(self.all_symbols)
            )
        return int(self._by_symbol[symbol]["instrument_token"])
    def tick_size(self, symbol: str) -> float:
        """The smallest legal price increment. Day 2's engine rejects anything that is not a multiple."""
        return float(self._by_symbol[symbol].get("tick_size", 0.05))
def load_universe() -> Universe:
    """Parse the YAML, or exit telling the user how to create it."""
    if not UNIVERSE_PATH.exists():
        raise SystemExit(f"No universe at {UNIVERSE_PATH}.\n{HINT}")
    data = yaml.safe_load(UNIVERSE_PATH.read_text())
    if not data or not data.get("stocks"):
        raise SystemExit(f"{UNIVERSE_PATH} has no stocks in it.\n{HINT}")
    return Universe(data)