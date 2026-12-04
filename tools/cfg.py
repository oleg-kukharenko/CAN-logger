#!/usr/bin/env python3
"""Print one value of a YAML file for shell scripts.

    cfg.py FILE KEY.PATH

A scalar is printed as is, a list one item per line. A leading "~/" is
expanded to the home directory. A missing key is an error (exit 1): scripts
have no built-in defaults.

Local values: when NAME.local.yaml exists next to NAME.yaml, its values
replace those of NAME.yaml (it is not committed: the address of your own Pi,
extra scenarios). It may only set keys that NAME.yaml has, with a value of
the same kind (section, list or single value); anything else is an error.
"""
import os
import sys

import yaml


def kind(value):
    if isinstance(value, dict):
        return "section"
    if isinstance(value, list):
        return "list"
    return "single value"


def overlay(base, local, path, origin):
    """base with the values of local; every key of local must be in base."""
    if not isinstance(local, dict):
        raise ValueError(f"{origin}: {path or 'the file'} must be a section")
    merged = dict(base)
    for key, value in local.items():
        full = f"{path}.{key}" if path else str(key)
        if key not in base:
            raise ValueError(f"{origin}: unknown key {full}")
        if kind(value) != kind(base[key]):
            raise ValueError(f"{origin}: {full} must be a {kind(base[key])}")
        merged[key] = overlay(base[key], value, full, origin) if isinstance(value, dict) else value
    return merged


def load(path):
    with open(path, encoding="utf-8") as f:
        node = yaml.safe_load(f)
    root, ext = os.path.splitext(path)
    local = f"{root}.local{ext}"
    if os.path.exists(local):
        with open(local, encoding="utf-8") as f:
            node = overlay(node, yaml.safe_load(f) or {}, "", local)
    return node


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    path, key = sys.argv[1], sys.argv[2]
    try:
        node = load(path)
    except ValueError as error:
        print(error, file=sys.stderr)
        return 1
    for part in key.split("."):
        if not isinstance(node, dict) or part not in node:
            print(f"{path}: key {key} not set", file=sys.stderr)
            return 1
        node = node[part]
    if isinstance(node, dict):
        print(f"{path}: {key} is a section, not a value", file=sys.stderr)
        return 1
    for item in node if isinstance(node, list) else [node]:
        text = str(item)
        print(os.path.expanduser(text) if text.startswith("~/") else text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
