"""Times, counts and names in words."""

import os


def clock(msec: int) -> str:
    seconds = max(0, msec) // 1000
    return f"{seconds // 60}:{seconds % 60:02d}"


def parse_clock(text: str) -> int | None:
    """msec from "90", "1:30" or "1:02:30.5", None if it isn't a time."""
    total = 0.0
    try:
        for part in text.strip().split(":"):
            total = total * 60 + float(part)
            if not 0 <= total < 1e6:
                return None
    except ValueError:
        return None
    return int(total * 1000)


def about(msec: float) -> str:
    """How long, roughly: "about 40 min"."""
    minutes = round(msec / 60000)
    if minutes < 1:
        return "under a minute"
    return f"about {minutes // 60} h {minutes % 60} min" if minutes >= 60 else f"about {minutes} min"


def count(number: int, thing: str) -> str:
    return f"{number:,} {thing}{'' if number == 1 else 's'}"


def either(words, last: str = "or") -> str:
    """"a, b or c"."""
    words = list(words)
    return f" {last} ".join([", ".join(words[:-1]), words[-1]] if len(words) > 1 else words)


def shown(path: str) -> str:
    """path as text: a file name can be any bytes, and only UTF-8 shows."""
    return os.fsencode(path).decode("utf-8", "replace")


def demo_name(path: str) -> str:
    return shown(os.path.splitext(os.path.basename(path))[0])
