"""Dataclasses kept in JSON files."""

import contextlib
import enum
import functools
import json
import os
import typing
from dataclasses import fields, is_dataclass


@functools.cache
def _types(kind: type) -> dict[str, type]:
    hints = typing.get_type_hints(kind)
    return {field.name: hints[field.name] for field in fields(kind)}


def build(kind: type, data):
    """A kind from its JSON; fields it doesn't have take their defaults, ones not
    known are left out. ValueError when it isn't one."""
    if is_dataclass(kind):
        if not isinstance(data, dict):
            raise ValueError(f"{data!r:.50} isn't a {kind.__name__}")
        if hasattr(kind, "migrate"):
            data = kind.migrate(data)
        try:
            return kind(**{name: build(of, data[name]) for name, of in _types(kind).items() if name in data})
        except TypeError as error:
            raise ValueError(str(error)) from error
    if typing.get_origin(kind) is list:
        if not isinstance(data, list):
            raise ValueError(f"{data!r:.50} isn't a list")
        return [build(typing.get_args(kind)[0], item) for item in data]
    if issubclass(kind, enum.Enum):
        return kind(data)
    if type(data) is not kind:
        raise ValueError(f"{data!r:.50} isn't a {kind.__name__}")
    return data


def save(path: str, value) -> None:
    """Replaces the file at once, so it's never half written."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".new", "w", encoding="utf-8") as file:
        json.dump(value, file, default=vars, indent=1)
    os.replace(path + ".new", path)


def read(kind: type, path: str, default):
    """What save() kept, default when there's nothing. A file that can't be read is
    set aside as <path>.bad."""
    try:
        with open(path, encoding="utf-8") as file:
            return build(kind, json.load(file))
    except OSError:
        return default
    except ValueError:
        with contextlib.suppress(OSError):
            os.replace(path, path + ".bad")
        return default
