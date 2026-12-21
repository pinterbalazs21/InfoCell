import hashlib
import os
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ARC1 = ROOT.parent / "ARC-AGI" / "data" / "training"
ARC2 = ROOT.parent / "ARC-AGI-2" / "data"
DEV_IDS = Path(__file__).with_name("arc2-dev.txt")


def ids_in(folder):
    return sorted(f[:-5] for f in os.listdir(folder) if f.endswith(".json"))


def split(mode):
    if mode == "dev":
        ids = DEV_IDS.read_text(encoding="ascii").splitlines()
        if len(ids) != 275 or len(set(ids)) != 275 or any(not re.fullmatch("[a-f0-9]{8}", t) for t in ids):
            raise ValueError(f"Invalid dev split in {DEV_IDS}")
        return ids, ARC2 / "training"
    if mode == "sealed":
        old = set(ids_in(ARC1))
        new = [t for t in ids_in(ARC2 / "training") if t not in old]
        new.sort(key=lambda t: hashlib.sha256(f"arc2-holdout:{t}".encode()).hexdigest())
        if len(new) != 609:
            raise ValueError(f"Expected 609 new training tasks, found {len(new)}")
        return new[:200], ARC2 / "training"
    if mode == "holdout":
        used = set(split("dev")[0]) | set(split("sealed")[0]) | set(ids_in(ARC1))
        ids = [t for t in ids_in(ARC2 / "training") if t not in used]
        if len(ids) != 134:
            raise ValueError(f"Expected 134 holdout tasks, found {len(ids)}")
        return ids, ARC2 / "training"
    if mode == "arc1":
        return ids_in(ARC1), ARC1
    if mode == "arc2":
        return ids_in(ARC2 / "training"), ARC2 / "training"
    if mode == "official":
        seen = set(re.findall(r"ARC-2 evaluation ([a-f0-9]{8}) ", (ROOT / "notes.txt").read_text()))
        ids = [t for t in ids_in(ARC2 / "evaluation") if t not in seen]
        if len(ids) != 119:
            raise ValueError(f"Expected 119 official tasks, found {len(ids)}")
        return ids, ARC2 / "evaluation"
    raise ValueError(mode)
