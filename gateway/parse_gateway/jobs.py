"""In-memory job store. A scene is one upload → its reconstruction + rearrangement result.
Artifacts live on disk under the job's workdir; the store tracks status/result/error."""
from __future__ import annotations

import time
from dataclasses import dataclass, field
from enum import Enum
from pathlib import Path
from threading import Lock
from typing import Dict, Optional


class Status(str, Enum):
    QUEUED = "queued"
    RECONSTRUCTING = "reconstructing"  # video → frames → COLMAP + msplat
    REARRANGING = "rearranging"        # engine: prompt → candidates → render + result
    DONE = "done"
    ERROR = "error"


@dataclass
class Job:
    scene_id: str
    prompt: str
    target_label: str
    workdir: Path
    status: Status = Status.QUEUED
    error: Optional[str] = None
    result: Optional[dict] = None  # RearrangeResult (contracts/schemas/result.schema.json)
    created_at: float = field(default_factory=time.time)
    updated_at: float = field(default_factory=time.time)

    def touch(self, *, status: Status = None, error: str = None, result: dict = None) -> None:
        if status is not None:
            self.status = status
        if error is not None:
            self.error = error
        if result is not None:
            self.result = result
        self.updated_at = time.time()


class JobStore:
    def __init__(self) -> None:
        self._jobs: Dict[str, Job] = {}
        self._lock = Lock()

    def add(self, job: Job) -> None:
        with self._lock:
            self._jobs[job.scene_id] = job

    def get(self, scene_id: str) -> Optional[Job]:
        with self._lock:
            return self._jobs.get(scene_id)
