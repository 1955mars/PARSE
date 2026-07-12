"""Normalization tests — the reliability layer between a messy VLM reply and the C++ flat-JSON parser.
No model is loaded (mlx import is deferred), so these run anywhere."""
import json

from parse_ml.material import normalize
from parse_ml.presets import PRESETS, canonical


def test_clean_json_passthrough():
    r = normalize('{"material":"wood","density_kg_m3":650,"friction":0.5,"restitution":0.05,"is_static":true,"confidence":0.9}')
    assert r["material"] == "wood"
    assert r["density_kg_m3"] == 650.0
    assert r["is_static"] is True
    assert r["confidence"] == 0.9


def test_markdown_fenced_json():
    reply = "Here is the answer:\n```json\n{\"material\": \"ceramic\", \"density_kg_m3\": 2300}\n```"
    r = normalize(reply)
    assert r["material"] == "ceramic"
    assert r["density_kg_m3"] == 2300.0


def test_extracts_real_json_after_junk_prefix():
    # Qwen3-VL-4B sometimes emits a stray "{" + noise before the real object; keep the VLM's own numbers.
    reply = ('{\n 2024-06-15 12:00:00\n'
             '{"material":"wood","density_kg_m3":600,"friction":0.3,"restitution":0.5,'
             '"is_static":true,"confidence":0.95}')
    r = normalize(reply)
    assert r["material"] == "wood"
    assert r["density_kg_m3"] == 600.0      # the model's value, not the 700 preset
    assert r["friction"] == 0.3
    assert r["confidence"] == 0.95


def test_last_valid_object_wins():
    r = normalize('{"material":"plastic"} then corrected to {"material":"metal","density_kg_m3":7800}')
    assert r["material"] == "metal"
    assert r["density_kg_m3"] == 7800.0


def test_missing_density_filled_from_preset():
    r = normalize('{"material":"metal"}')
    assert r["material"] == "metal"
    assert r["density_kg_m3"] == PRESETS["metal"]["density_kg_m3"]   # filled, not zero
    assert r["density_kg_m3"] > 0


def test_material_alias_maps_to_preset():
    r = normalize('{"material":"a wooden oak table","is_static":true}')
    assert r["material"] == "wood"
    assert r["is_static"] is True


def test_no_json_sniffs_reply_text():
    r = normalize("The object appears to be made of porcelain.")
    assert r["material"] == "ceramic"          # porcelain -> ceramic alias
    assert r["density_kg_m3"] > 0


def test_garbage_reply_is_unknown_but_valid():
    r = normalize("")
    assert r["material"] == "unknown"
    assert r["density_kg_m3"] == PRESETS["unknown"]["density_kg_m3"]
    # always a complete, C++-parseable object
    for k in ("material", "density_kg_m3", "friction", "restitution", "is_static", "confidence"):
        assert k in r
    json.dumps(r)  # serializable


def test_implausible_values_clamped():
    r = normalize('{"material":"plastic","friction":-5,"restitution":9,"density_kg_m3":-3}')
    assert 0.0 <= r["friction"] <= 2.0
    assert 0.0 <= r["restitution"] <= 1.0
    assert r["density_kg_m3"] > 0                # negative density replaced by preset


def test_canonical():
    assert canonical("STEEL") == "metal"
    assert canonical("wooden") == "wood"
    assert canonical("nonsense") == "unknown"
