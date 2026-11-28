#!/usr/bin/env python3
"""The project Party Line, shared by Switchyard and its interactive agents."""
import argparse
import contextlib
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import time


def one_line(text, limit=2000):
    return " ".join("".join(c if c.isprintable() else " " for c in text).split())[:limit]


def display_post(line):
    match=re.match(r"^(\S+)  \*\*(.+?)\*\*  (.*)$",line)
    if not match:
        return one_line(line)
    stamp, sender, message = match.groups()
    return f"{stamp.split('T')[-1].removesuffix('Z')}  {sender}  ›  {one_line(message)}"


class Room:
    def __init__(self, session):
        if not re.fullmatch(r"yard-[0-9a-f]{14}", session):
            raise ValueError("Run this command in a Switchyard agent session.")
        self.root = Path(os.getenv("ARF_FLEET_HOME", Path.home()/".arf"/"fleet"))/session
        self.root.mkdir(mode=0o700, parents=True, exist_ok=True)

    @contextlib.contextmanager
    def lock(self):
        with (self.root/"switchyard.lock").open("a") as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            yield

    def save(self, name, value):
        dest = self.root/name
        with tempfile.NamedTemporaryFile(mode="w", dir=self.root, delete=False) as f:
            try:
                json.dump(value, f, ensure_ascii=False)
                f.flush()
                os.replace(f.name, dest)
            finally:
                if os.path.exists(f.name):
                    os.unlink(f.name)

    def load(self, name):
        try:
            return json.loads((self.root/name).read_text())
        except FileNotFoundError:
            return {}

    def configure(self, **changes):
        with self.lock():
            cfg = self.load("chief.json")
            cfg.update(changes)
            self.save("chief.json", cfg)

    def post(self, sender, message):
        message = one_line(message)
        if not message:
            raise ValueError("Write a message first.")
        with self.lock(), (self.root/"partyline.md").open("a") as out:
            out.write(f"{time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}  **{one_line(sender,80)}**  {message}\n")

    def posts(self):
        try:
            with (self.root/"partyline.md").open("rb") as f:
                end = f.seek(0, 2)
                start = max(0, end-65536)
                f.seek(start)
                if start:
                    f.readline()
                return f.read().decode(errors="replace").splitlines()[-120:]
        except FileNotFoundError:
            return []

    def observe(self, fleet):
        with self.lock():
            if fleet != self.load("fleet.json"):
                self.save("fleet.json", fleet)

    def brief(self, include_posts=False):
        cfg = self.load("chief.json")
        chief = cfg.get("chief", "")
        lines = ["Chief   " + (chief or "Unassigned"), "Mandate   " + (cfg.get("mandate") or "Set priorities with i."), "", "Worker activity"]
        if include_posts and chief:
            dispatches=[line for line in self.posts() if line.partition("  ")[2].startswith("**"+chief+"**  ")]
            if dispatches:
                lines[-1:]=["Chief’s dispatches", *(display_post(item) for item in reversed(dispatches[-4:])), "", "Worker activity"]
        for name, observations in self.load("fleet.json").items():
            if name != chief:
                lines.append(name)
                lines.extend("  "+item for item in observations)
        return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description="Communicate with the agents in this Switchyard project.")
    parser.add_argument("action", choices=["who","say","read","inbox","brief","watch"])
    parser.add_argument("words", nargs="*")
    parser.add_argument("--timeout", type=int, default=25)
    args = parser.parse_args()
    room = Room(os.getenv("PARTY_SESSION",""))
    name = os.getenv("PARTY_NAME","operator")
    if args.action == "say":
        room.post(name, " ".join(args.words))
    elif args.action == "who":
        print("\n".join(room.load("fleet.json")))
    elif args.action in ("read","inbox"):
        lines = room.posts()
        if args.action == "inbox":
            lines = [line for line in lines if "@"+name in line.split("**  ",1)[-1].split()]
        print("\n".join(lines[-45:]))
    else:
        def report():
            cfg = room.load("chief.json")
            own = "**"+cfg.get("chief","")+"**"
            posts = [line for line in room.posts() if own not in line.split("  ",2)[1:2]]
            return room.brief()+"\n\nParty Line\n"+"\n".join(posts[-12:])
        cursor = "watch-"+hashlib.sha256(name.encode()).hexdigest()[:20]+".json"
        def digest(value):
            return hashlib.sha256(value.encode()).hexdigest()
        value = report()
        if args.action == "watch":
            previous = room.load(cursor) or digest(value)
            deadline = time.monotonic()+max(1,min(60,args.timeout))
            while True:
                cfg = room.load("chief.json")
                if not cfg.get("watch",True):
                    print("Watch paused by operator.")
                    return
                if digest(value) != previous:
                    break
                if time.monotonic() >= deadline:
                    print("No new worker activity.")
                    return
                time.sleep(.4)
                value = report()
        room.save(cursor, digest(value))
        print(value)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
