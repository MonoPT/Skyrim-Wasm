"""Isolated models for artifact identity and VM-owned references."""

from dataclasses import dataclass
from hashlib import sha256
from importlib.metadata import version
import platform

import wasmtime as wasm

from compiler import check_policy, lower


@dataclass(frozen=True)
class Key:
    content: str
    identity: tuple
    compiler: str
    runtime: str
    target: str
    configuration: str
    abi: int
    semantics: str


def key_for(data, owner, function):
    return Key(
        content=sha256(data).hexdigest(),
        identity=(owner, "", function.name, function.parameters, function.result),
        compiler="phase-b-1",
        runtime=version("wasmtime"),
        target=platform.platform(),
        configuration="fuel",
        abi=1,
        semantics="openpapyrus-15511129",
    )


class ModuleCache:
    """One trusted in-memory cache per engine. No native artifacts on disk."""

    def __init__(self, engine):
        self.engine = engine
        self.entries = {}

    def prepare(self, owner, function, data, allowed, denied, enabled=True):
        check_policy(function, allowed, denied, enabled)

        key = key_for(data, owner, function)

        if key in self.entries:
            return self.entries[key]

        binary = lower(function)
        module = wasm.Module(self.engine, binary)

        self.entries[key] = module

        return module


@dataclass(frozen=True)
class Ticket:
    generation: int
    number: int


class Registry:
    """Model the host owner on one thread. Never pass a game pointer to WASM."""

    def __init__(self):
        self.generation = 1
        self.sequence = 0
        self.references = {}
        self.live = {}
        self.events = []

    def retain(self, handle, kind):
        if self.live.get(handle) != kind:
            raise ValueError("missing object or incorrect type")

        if handle not in self.references:
            self.events.append(("retain", handle))

        self.sequence += 1
        ticket = Ticket(self.generation, self.sequence)
        self.references.setdefault(handle, set()).add(ticket)

        return ticket

    def resolve(self, ticket, kind):
        for handle, owners in self.references.items():
            if ticket in owners and self.live.get(handle) == kind:
                return handle

        raise ValueError("stale or unavailable object")

    def release(self, ticket):
        for handle, owners in self.references.items():
            if ticket in owners:
                owners.remove(ticket)

                if not owners:
                    del self.references[handle]
                    self.events.append(("release", handle))

                return

        raise ValueError("already released")

    def reset(self):
        for handle in self.references:
            self.events.append(("release", handle))

        self.references.clear()
        self.live.clear()
        self.generation += 1
        self.sequence = 0
