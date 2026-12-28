"""Launch Library cache policy, shared test cases with Android LaunchSchedule."""
from email.utils import format_datetime, parsedate_to_datetime
import os
from pathlib import Path
import re
import struct
import tempfile
import threading
import time
from urllib.error import HTTPError

PERIOD = 20 * 60
RETRY = 5 * 60
DAY = 86400
LIMIT = 6_000_000
_lock = threading.Lock()


def retry_after(value, now):
    value = (value or "").strip()
    try:
        if re.fullmatch("[0-9]+", value):
            seconds = int(value.lstrip("0") or "0")
            if seconds > (2**63-1) // 1000:
                return PERIOD
        else:
            # The email parser also accepts named US zones, trailing text
            # and a mismatched weekday. Android's RFC 1123 parser rejects them.
            match = re.fullmatch(r"(?:([a-z]{3}), )?[0-9]{1,2} [a-z]{3} [1-9][0-9]{3} "
                                 r"[0-9]{2}:[0-9]{2}(?::[0-9]{2})? (gmt|[+-][0-9]{2}(?:[0-9]{2})?)",
                                 value, re.ASCII | re.IGNORECASE)
            if not match:
                return PERIOD
            # The email parser treats +01 as one minute and normalizes
            # offsets such as +1260. Java's ZoneOffset is bounded by ±18:00.
            zone = match[2]
            if zone[0] in "+-":
                if len(zone) == 3:
                    value += "00"
                if int(value[-2:]) >= 60 or int(value[-4:]) > 1800:
                    return PERIOD
            date = parsedate_to_datetime(value.replace("-0000", "+0000"))
            if date.tzinfo is None or (match[1] and match[1].lower() != format_datetime(date)[:3].lower()):
                return PERIOD
            seconds = date.timestamp() - now
        return min(DAY, max(60, seconds))
    except (ValueError, OverflowError, OSError, TypeError):
        return PERIOD


def write(path, data, now):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as temp:
        tmp = Path(temp.name)
        try:
            temp.write(data)
            temp.flush()
            os.utime(tmp, (now, now))
            tmp.replace(path)
        finally:
            tmp.unlink(missing_ok=True)


def load(folder, offline, first, fetch, decode):
    """Return a validated snapshot, failure flag and seconds until next request."""
    with _lock:
        path, attempt = folder / "launches.json", folder / "launches.attempt"
        now = time.time()
        saved = None
        try:
            info = path.stat()
            downloaded = info.st_mtime
            if info.st_size <= LIMIT and 0 <= now-downloaded <= DAY:
                saved = decode(path.read_bytes(), int(downloaded//60))
        except (OSError, LookupError, AttributeError, TypeError, ValueError, OverflowError, RecursionError, struct.error):
            pass  # corrupt or partial cached JSON must not block a fresh request
        if offline:
            return saved, True, PERIOD
        try:
            last = attempt.stat().st_mtime
        except FileNotFoundError:
            last = 0
        later = 0 < last <= now and (not saved or last > downloaded)
        if saved and now-downloaded < PERIOD:
            return saved, later, PERIOD-(now-downloaded)
        if later:
            delay = RETRY  # empty markers from earlier releases or interrupted downloads
            try:
                with attempt.open("rb") as f:
                    ms, _ = struct.unpack(">q?", f.read(10))
                if 60000 <= ms <= DAY*1000:
                    delay = ms/1000
            except (OSError, struct.error):
                pass
            if now-last < delay:
                return saved, True, delay-(now-last)
        if first and saved:
            return saved, False, 0  # draw the snapshot before waiting for HTTPS
        delay = RETRY
        try:
            folder.mkdir(parents=True, exist_ok=True)
            write(attempt, b"", now)
            data = fetch()
            delay = PERIOD  # a malformed 200 still consumed the request
            downloaded = time.time()
            product = decode(data, int(downloaded//60))
            write(path, data, downloaded)
            return product, False, PERIOD
        except Exception as error:
            limited = isinstance(error, HTTPError) and error.code == 429
            if limited:
                delay = retry_after(error.headers.get("Retry-After") if error.headers else None, time.time())
            if isinstance(error, HTTPError) and error.fp is not None:
                error.fp.close()
            try:
                write(attempt, struct.pack(">q?", round(delay*1000), limited), time.time())
            except OSError:
                pass  # the in-memory deadline still applies
            print(f"Launch Library: {error}; retry in {delay:g} s", flush=True)
            return saved, True, delay
