"""SI material presets — mirror engine/src/modules/material/MaterialClassifier.cpp so the VLM reply
we hand back always carries physically-sensible props (the C++ flat-JSON parser requires a density)."""

# density kg/m^3, friction, restitution
PRESETS = {
    "wood":    {"density_kg_m3": 700.0,  "friction": 0.50, "restitution": 0.05},
    "ceramic": {"density_kg_m3": 2300.0, "friction": 0.60, "restitution": 0.05},
    "plastic": {"density_kg_m3": 950.0,  "friction": 0.40, "restitution": 0.30},
    "metal":   {"density_kg_m3": 7800.0, "friction": 0.42, "restitution": 0.20},
    "glass":   {"density_kg_m3": 2500.0, "friction": 0.35, "restitution": 0.10},
    "fabric":  {"density_kg_m3": 300.0,  "friction": 0.70, "restitution": 0.02},
    "stone":   {"density_kg_m3": 2600.0, "friction": 0.60, "restitution": 0.05},
    "unknown": {"density_kg_m3": 1000.0, "friction": 0.50, "restitution": 0.10},
}

# map free-text material words the VLM might use onto a preset key
_ALIASES = {
    "wooden": "wood", "timber": "wood", "oak": "wood", "pine": "wood", "teak": "wood",
    "porcelain": "ceramic", "clay": "ceramic", "terracotta": "ceramic", "pottery": "ceramic",
    "steel": "metal", "iron": "metal", "aluminium": "metal", "aluminum": "metal", "brass": "metal",
    "concrete": "stone", "marble": "stone", "granite": "stone", "brick": "stone",
    "cloth": "fabric", "textile": "fabric", "upholstery": "fabric", "leather": "fabric",
}


def canonical(name: str) -> str:
    """Map an arbitrary material string to a known preset key."""
    if not name:
        return "unknown"
    n = name.strip().lower()
    if n in PRESETS:
        return n
    if n in _ALIASES:
        return _ALIASES[n]
    for key in list(PRESETS) + list(_ALIASES):     # substring match ("wooden table" -> wood)
        if key in n:
            return _ALIASES.get(key, key)
    return "unknown"
