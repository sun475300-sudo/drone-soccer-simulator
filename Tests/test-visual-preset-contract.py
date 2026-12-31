#!/usr/bin/env python3
"""Static contract checks for the visual-quality presets and venue dressing.

These are source-inspection checks only: they do not compile Unreal, render a
frame, or measure GPU time. They guard against a preset silently losing a
branch, a quality name drifting away from the HUD buttons, or a "visual only"
piece accidentally claiming collision.

Run: python3 Tests/test-visual-preset-contract.py
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "Source" / "ImperialWingsSimulator"
FX = (SRC / "ImperialPresentationEffects.cpp").read_text(encoding="utf-8")
HUD = (SRC / "ImperialHUD.cpp").read_text(encoding="utf-8")
ARENA = (SRC / "PrototypeArenaBuilder.cpp").read_text(encoding="utf-8")
DRONE = (SRC / "SoccerDronePawn.cpp").read_text(encoding="utf-8")
L10N = (SRC / "ImperialLocalization.cpp").read_text(encoding="utf-8")


class VisualPresetContract(unittest.TestCase):
    def test_set_visual_quality_accepts_low_medium_high_and_legacy_aliases(self):
        m = re.search(r"bool AImperialPresentationEffects::SetVisualQuality\(.*?\)\s*\{(.*?)\n\s*QualityName=Name", FX, re.S)
        self.assertIsNotNone(m)
        line = m.group(1)
        for name in ("Low", "Balanced", "Medium", "High", "Cinematic"):
            self.assertIn(f'TEXT("{name}")', line, name)

    def test_every_preset_branch_exists_for_resolution_and_lumen(self):
        # Low must genuinely reduce internal resolution and Lumen quality, and High/Cinematic stay.
        self.assertRegex(FX, r"r\.ScreenPercentage.*bLow \? 70\.f : bBalanced \? 83\.f : 100\.f")
        for prop in ("LumenSceneLightingQuality", "LumenFinalGatherQuality", "LumenReflectionQuality"):
            self.assertRegex(FX, rf"{prop} = bLow \? \.5f : bBalanced \? 1\.f : bCinematic \? 2\.f : 1\.5f")
        self.assertRegex(FX, r"Capacity = bLow \? 64 : bBalanced \? 96 : bCinematic \? 256 : 192")

    def test_hud_buttons_cover_the_displayed_names(self):
        for label in ('TEXT("LOW")', 'TEXT("MEDIUM")', 'TEXT("HIGH")', 'TEXT("CINEMA")'):
            self.assertIn(label, HUD)
        self.assertIn('Quality==TEXT("Low")', HUD)
        self.assertIn('Quality==TEXT("Medium")', HUD)
        self.assertIn('Quality==TEXT("High")', HUD)
        self.assertIn('Quality==TEXT("Cinematic")', HUD)
        self.assertIn('N==TEXT("VisualLow")', HUD)
        self.assertIn('V->SetVisualQuality(TEXT("Medium"))', HUD)

    def test_new_quality_labels_are_localized(self):
        for key, ko in (("LOW", "낮음"), ("MEDIUM", "중간")):
            self.assertRegex(L10N, rf'\{{TEXT\("{key}"\), TEXT\("{ko}"\)\}}')

    def test_venue_dressing_is_instanced_visual_only(self):
        block = ARENA[ARENA.index("Sports-venue dressing"):ARENA.index("if (bCreateLights)")]
        for name in ("RibbonBoard", "WallAccent", "DecorPylon"):
            self.assertIn(name, block, name)
        # Piece() calls in this block must not pass the collision flag (5th argument) as true.
        calls = re.findall(r"Piece\(([^;]*?)\);", block)
        self.assertTrue(calls)
        for call in calls:
            args = call.split(",")
            # name, mesh, mat, position, size => >=5 args means no bool args appended
            self.assertGreaterEqual(len(args), 5)
            tail = ",".join(args[5:]).strip()
            self.assertNotIn("true", tail.replace(" ", ""), call)

    def test_guard_paint_values_are_consistent(self):
        self.assertIn("GuardMaterial=Material(FLinearColor(.74f,.76f,.70f),0)", DRONE)
        self.assertIn("FLinearColor(.74f,.76f,.70f),FLinearColor(.42f,.40f,.34f)", DRONE)


if __name__ == "__main__":
    unittest.main(verbosity=2)
