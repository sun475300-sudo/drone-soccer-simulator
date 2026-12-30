"""Drone soccer over SDACS: rules, roles, team spacing, a person joining in and the adapting opponent."""
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT/"Bridge")]
import drone_soccer as soccer
from drone_soccer_levels import LEVELS
from sdacs_bridge import GuidanceBridge

REPO = Path(os.environ.get("SDACS_REPO", str(ROOT.parent/"swarm-drone-atc")))
PADS = np.array([[-6.5, y, 0.2] for y in (0, -1.25, -2.5, 1.25, 2.5)]
                + [[6.5, y, 0.2] for y in (0, 1.25, 2.5, -1.25, -2.5)])


class Court:
    """The game's side of the link: a plain autopilot, no contacts, and one aircraft flown by hand."""

    def __init__(self, bridge, person=None, newer=False):
        self.bridge, self.person = bridge, person
        self.more = [{"autonomous": not person or i != person[0]} if newer else {}  # the released game does not send this
                     for i in range(10)]
        self.p, self.v = PADS.copy(), np.zeros((10, 3))
        self.time, self.command, self.request, self.last = 0.0, 1, 0, None
        self.scoreboard = {}  # nor this

    def press(self, mode):
        self.command += 1
        self.mode = mode

    def ask(self, dt=0.1, *, count=10, interval=None, **more):
        self.request += 1
        timing = {} if interval is None else {"sample_interval_s": interval}
        self.last = self.bridge.step({
            "protocol_version": 2, "session_id": "12345678-1234-4234-8234-123456789abc",
            "command_id": self.command, "request_id": self.request, "mode": self.mode, "dt": dt,
            "drones": [dict(id=i, position_m=self.p[i].tolist(), velocity_mps=self.v[i].tolist(),
                            home_m=(PADS[i]+[0, 0, .05]).tolist(), **{**self.more[i], **more.get(str(i), {})})
                       for i in range(count)], **timing, **self.scoreboard})
        return self.last

    def run(self, seconds, each=None):
        for _ in range(round(seconds*10)):
            answer = self.ask()
            targets = np.array([t["target_m"] for t in answer["targets"]])
            if self.person is not None:
                targets[self.person[0]] = self.person[1](self.time)
            for _ in range(4):
                wanted = np.clip(0.8*(targets-self.p), [-2.2, -2.2, -1.2], [2.2, 2.2, 1.5])
                self.v += np.clip(1.6*(wanted-self.v), -3.2, 3.2)*0.025
                self.p += self.v*0.025
                self.p[:, 2] = np.maximum(self.p[:, 2], 0.2)
            self.time += 0.1
            if each:
                each(answer)
        return self.last


class RefereeTests(unittest.TestCase):
    def judge(self, steps, released=False):
        transit, offside, score, penalties = np.zeros((10, 2, 2), int), *(np.zeros(2, int) for _ in range(3))
        for before, after in zip(steps, steps[1:]):
            soccer.referee(before, after, transit, offside, score, penalties, released=released)
        return score.tolist(), offside.tolist(), penalties.tolist()

    def path(self, drone, xs, y=0.0, z=3.0):
        steps = []
        for x in xs:
            p = PADS.copy()
            p[:, 0] *= 0.8  # everybody waits in the own half
            p[drone] = [x, y, z]
            steps.append(p)
        return steps

    def test_only_the_striker_scores_and_the_whole_ball_must_pass(self):
        self.assertEqual(self.judge(self.path(0, [6.0, 6.5, 7.0])), ([1, 0], [1, 0], [0, 0]))
        self.assertEqual(self.judge(self.path(1, [6.0, 6.5, 7.0])), ([0, 0], [0, 0], [0, 0]))
        self.assertEqual(self.judge(self.path(0, [6.0, 6.7])), ([0, 0], [0, 0], [0, 0]))
        self.assertEqual(self.judge(self.path(0, [6.0, 6.5, 7.0], y=0.12)), ([0, 0], [0, 0], [0, 0]))

    def test_roundoff_at_either_face_of_the_goal(self):
        for team, sign in enumerate((1, -1)):
            for first, last in ((math.nextafter(6.22, 6.5), 6.9), (6.1, math.nextafter(6.78, 6.5))):
                with self.subTest(team=team, first=first, last=last):
                    steps = self.path(team*5, [sign*first, sign*6.5, sign*last])
                    self.assertEqual(self.judge(steps)[0][team], 1)
                    self.assertEqual(self.judge(steps, released=True)[0][team], 0)
            for first, last in ((6.220001, 6.9), (6.1, 6.779999)):
                self.assertEqual(self.judge(self.path(team*5, [sign*first, sign*last]))[0][team], 0)

    def test_a_ball_that_slides_over_the_rim_counts_except_in_the_released_game(self):
        steps = []
        for x, y in ((6.1, .4), (6.23, .27), (6.38, .12), (6.43, .09), (6.5, .05), (6.7, .03), (6.9, .2)):
            steps += self.path(0, [x], y=y)
        self.assertEqual(self.judge(steps), ([1, 0], [1, 0], [0, 0]))
        self.assertEqual(self.judge(steps, released=True), ([0, 0], [0, 0], [0, 0]))
        self.assertEqual(self.judge(self.path(0, [6.1, 6.9], y=0.8))[0], [0, 0])

    def test_the_team_stays_offside_until_everyone_is_home(self):
        there, back = self.path(0, [6.0, 7.0]), self.path(0, [7.0, 3.0, 0.1, -0.1, -0.3], y=2.0)
        self.assertEqual(self.judge(there+back[:4])[1], [1, 0])
        self.assertEqual(self.judge(there+back)[1], [0, 0])

    def test_a_brief_team_retreat_between_two_samples_allows_the_next_goal(self):
        for team, home in enumerate((-1, 1)):
            striker = 5*team
            attack = self.path(striker, [-home*6.1, -home*6.9])
            for start, overlap in ((.23, True), (.21, False)):
                for count in (1, 2, 10):
                    retreat = []
                    for dx in np.linspace(0, .04, count+1):
                        frame = self.path(striker, [home*(.19+dx)])[0]
                        frame[striker+1] = [home*(start-dx), 1, 3]
                        retreat.append(frame)
                    again = self.path(striker, [-home*6.1, -home*6.9])
                    for frame in again:
                        frame[striker+1] = retreat[-1][striker+1]
                    steps = attack+retreat+again
                    score, offside, penalties = self.judge(steps)
                    self.assertEqual((score[team], offside[team], penalties[team]),
                                     (2, 1, 0) if overlap else (1, 1, 1))
                    if count == 1:
                        self.assertEqual(self.judge(steps, released=True)[2][team], 1)

    def test_scoring_again_while_offside_and_backing_into_the_own_ring_are_penalties(self):
        again = self.path(0, [6.0, 7.0])+self.path(0, [7.0, 6.0], y=2.0)+self.path(0, [6.0, 7.0])
        self.assertEqual(self.judge(again), ([1, 0], [1, 0], [1, 0]))
        self.assertEqual(self.judge(self.path(4, [-7.0, -6.5]))[2], [1, 0])

    def test_angled_reverse_entry_is_penalized_once_only_inside_the_own_ring(self):
        for team, sign in enumerate((-1, 1)):
            drone = team*5+2
            for count in (1, 8, 12, 24, 48, 96):
                steps = [self.path(drone, [sign*(6.5+d)], y=.08+.15*d)[0]
                         for d in np.linspace(.4, -.4, count+1)]
                self.assertEqual(self.judge(steps)[2][team], 1)
                self.assertEqual(self.judge(steps, released=True)[2][team], 0)
            for end_y, expected in ((-.3, 1), (.1, 0)):
                steps = self.path(drone, [sign*6.9], .3)+self.path(drone, [sign*6.1], end_y)
                self.assertEqual(self.judge(steps)[2][team], expected)

    @unittest.skipUnless(shutil.which("g++"), "needs a C++ compiler")
    def test_agrees_with_the_game_referee(self):
        """Both referees watch the same random flights through and around the rings."""
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder)/"judge.cpp"
            source.write_text(r'''
#include "DroneSoccerRules.h"
#include <cstdio>
int main(){using namespace drone_soccer;MatchRules R;std::array<Vec3,10> P;int k=0;double x,y,z;
while(std::scanf("%lf %lf %lf",&x,&y,&z)==3){P[k++]={x,y,z};if(k==10){k=0;R.Update(P,.1);
std::printf("%d %d %d %d %d %d\n",R.Score(0),R.Score(1),int(R.IsOffside(0)),int(R.IsOffside(1)),R.Penalties(0),R.Penalties(1));}}}''')
            game = ROOT/"Source/ImperialWingsSimulator"
            subprocess.run(["g++", "-std=c++17", "-I", str(game), str(source), str(game/"DroneSoccerRules.cpp"),
                            "-o", folder+"/judge"], check=True)
            rng, p = np.random.default_rng(5), PADS.copy()
            p[:, 2] = 3.0
            flights, aim = [], p.copy()
            for _ in range(12000):
                for i in range(10):
                    if np.linalg.norm(aim[i]-p[i]) < 0.1:
                        side = rng.choice([-1, 1])
                        x = rng.choice([5.8, 6.5, 7.2])  # in the ring, or beside it so that some brush the rim
                        aim[i] = ([side*x, *rng.normal([0, 3], 0.05 if x == 6.5 else 0.1)] if rng.random() < .8
                                  else [side*rng.uniform(0.1, 1), 2, 3])
                p = p+np.clip(aim-p, -0.25, 0.25)
                flights.append(p.copy())
            text = "\n".join(" ".join(map(repr, map(float, q))) for step in flights for q in step)
            lines = subprocess.run([folder+"/judge"], input=text, capture_output=True, text=True, check=True).stdout
            game_says = [list(map(int, line.split())) for line in lines.splitlines()]
            transit, offside, score, penalties = np.zeros((10, 2, 2), int), *(np.zeros(2, int) for _ in range(3))
            for before, after, expected in zip(flights, flights[1:], game_says[1:]):
                soccer.referee(before, after, transit, offside, score, penalties)
                self.assertEqual([*score, *offside, *penalties], expected)
            self.assertGreater(min(score), 10)
            self.assertGreater(min(penalties), 10)


class SoccerOverSdacsTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.memory = Path(self.folder.name)/"memory.json"

    def court(self, **options):
        court = Court(GuidanceBridge(REPO, play="soccer", memory=self.memory), **options)
        court.press("mission")
        return court

    def kick_off(self, court):
        for _ in range(19):
            court.ask(.5)
        court.p[:, 2] = 1.3
        if court.person:
            court.p[court.person[0]] = PADS[court.person[0]]
        self.assertIn("Kick-off", court.ask(.5)["notice"])

    def test_ready_targets_stay_in_bounds_near_the_walls(self):
        court = self.court()
        court.p[0] = [7.85, 3.302, .2]
        court.p[5] = [-7.85, -3.302, .2]
        targets = court.ask()["targets"]
        self.assertEqual(targets[0]["target_m"], [7.75, 3.25, .25])
        self.assertEqual(targets[5]["target_m"], [-7.75, -3.25, .25])
        self.assertEqual(targets[1]["target_m"], [-6.5, -1.25, .25])

    def test_restarted_bridge_holds_in_air_until_a_new_command(self):
        for newer in (False, True):
            with self.subTest(newer=newer):
                court = self.court(newer=newer)
                self.kick_off(court)
                court.p[:, 2] = 2.8
                if newer:
                    court.scoreboard = {"score": [1, 2]}
                court.bridge = GuidanceBridge(REPO)
                for i in range(10):
                    count = 9 if i == 3 else 10
                    answer = court.ask(count=count)
                    self.assertEqual(answer["mode"], "mission")
                    self.assertNotIn("soccer", answer)
                    self.assertEqual([t["stage"] for t in answer["targets"]], ["hold"]*count)
                    self.assertEqual([t["target_m"][2] for t in answer["targets"]], [2.8]*count)
                    court.p[:, 2] = 2.7
                court.press("mission")
                resumed = court.ask()
                self.assertEqual(resumed["soccer"]["score"], [0, 0])
                self.assertEqual({t["stage"] for t in resumed["targets"]} & {"ready", "hold"}, set())
                self.assertTrue(all(t["target_m"][2] > .25 for t in resumed["targets"]))
                court.bridge.reset()
                self.assertEqual(court.ask()["targets"][0]["stage"], "hold")
                court.press("return")
                self.assertTrue(all(t["stage"].startswith("return-") for t in court.ask()["targets"]))

    def test_restarted_bridge_waits_for_a_full_airborne_roster(self):
        court = self.court()
        court.p[:, 2] = 2.8
        self.assertNotIn("soccer", court.ask(count=9))
        resumed = court.ask()
        self.assertEqual([t["stage"] for t in resumed["targets"]], ["hold"]*10)
        self.assertNotIn("soccer", resumed)
        court.p[:, 2] = 2.7
        self.assertEqual([t["target_m"][2] for t in court.ask()["targets"]], [2.8]*10)
        court.press("mission")
        self.assertNotIn("ready", {t["stage"] for t in court.ask()["targets"]})

    def test_partial_roster_during_hold_or_return_before_auto(self):
        for mode in ("hold", "return"):
            with self.subTest(mode=mode):
                court = self.court(newer=True)
                court.p[:, 2] = 2.8
                court.press(mode)
                court.ask(count=9)
                court.ask()
                court.press("mission")
                answer = court.ask()
                self.assertGreater(answer["soccer"]["time_s"], 0)
                self.assertTrue(all(t["target_m"][2] > .25 for t in answer["targets"]))

    def test_auto_waits_for_the_missing_aircraft_after_a_restart(self):
        court = self.court(newer=True)
        court.p[:, 2] = 2.8
        court.ask()
        court.press("mission")
        self.assertNotIn("soccer", court.ask(count=9))
        answer = court.ask()
        self.assertGreater(answer["soccer"]["time_s"], 0)
        self.assertNotIn("hold", {t["stage"] for t in answer["targets"]})

    def test_new_auto_after_the_whistle_does_not_drop_the_airborne_fleet(self):
        for partial in (False, True):
            with self.subTest(partial=partial):
                self.check_airborne_restart(partial)

    def check_airborne_restart(self, partial):
        court = self.court(newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        court.p[:, 2] = 2.8
        court.scoreboard = {"score": [2, 1]}
        for _ in range(90):
            end = court.ask(.5, interval=2)
        self.assertTrue(end["soccer"]["over"])
        self.assertEqual(end["soccer"]["score"], [2, 1])
        self.assertTrue(all(t["stage"].startswith("return-") for t in court.ask()["targets"]))
        court.press("mission")
        if partial:
            self.assertNotIn("soccer", court.ask(count=9))
        resumed = court.ask()
        self.assertEqual(resumed["soccer"]["score"], [0, 0])
        self.assertFalse(resumed["soccer"]["over"])
        self.assertTrue(all(t["target_m"][2] > .25 for t in resumed["targets"]))
        self.assertFalse({"ready", "hold"} & {t["stage"] for t in resumed["targets"]})
        court.scoreboard = {"score": [3, 1]}
        self.assertEqual(court.ask()["soccer"]["score"], [1, 0])

    def test_ten_seconds_on_the_pads_then_everyone_plays_a_role(self):
        court = self.court()
        answer = court.run(9.5)
        self.assertEqual({t["stage"] for t in answer["targets"]}, {"ready"})
        self.assertLess(court.p[:, 2].max(), 0.3)
        self.assertLess(np.abs(court.p[:, :2]-PADS[:, :2]).max(), 0.02, "nobody slides about on the pads")
        stages = {t["stage"] for t in court.run(12)["targets"]}
        self.assertTrue(stages <= {"guard", "line-up", "shoot", "retreat"}, stages)
        self.assertGreater(court.p[:, 2].min(), 0.8)

    def test_a_scoring_team_goes_home_before_it_scores_again(self):
        for newer in (False, True):
            with self.subTest(newer_goal_judgement=newer):
                self.check_scoring(self.court(newer=newer))

    def check_scoring(self, court):
        seen, homes = [], []

        def watch(answer):
            state = answer["soccer"]
            if seen and state["score"] != seen[-1]["score"]:
                team = 0 if state["score"][0] != seen[-1]["score"][0] else 1
                self.assertFalse(seen[-1]["offside"][team], "scored while offside")
            if seen and seen[-1]["offside"][0] and not state["offside"][0]:
                homes.append(court.p[:5, 0].max())
            seen.append(state)
        court.run(100, watch)
        self.assertGreater(sum(seen[-1]["score"]), 2)
        self.assertEqual(seen[-1]["penalties"], [0, 0])
        self.assertTrue(homes and max(homes) < 0.1, homes)

    def test_team_mates_keep_apart(self):
        court, closest = self.court(), []

        def watch(_answer):
            if court.time > 16:
                closest.append(min(np.linalg.norm(court.p[i]-court.p[j])
                                   for i in range(10) for j in range(i) if i//5 == j//5))
        court.run(80, watch)
        self.assertGreater(min(closest), 0.45)
        self.assertGreater(np.percentile(closest, 5), 0.6)

    def test_the_set_ends_with_a_landing_and_the_next_press_starts_a_new_one(self):
        court = self.court()
        court.run(10+15+180)
        self.assertTrue(court.last["soccer"]["over"])
        court.run(50)
        parked = []
        court.run(60, lambda _answer: parked.append(np.linalg.norm(court.p-PADS, axis=1).max()))
        self.assertLess(max(parked), 0.35, "landed aircraft stay on their own pads")
        court.press("mission")
        self.assertEqual(court.run(1)["soccer"]["score"], [0, 0])
        self.assertFalse(court.last["soccer"]["over"])

    def test_hold_pauses_the_set_and_keeps_the_score(self):
        court = self.court()
        before = court.run(70)["soccer"]
        court.press("hold")
        self.assertEqual({t["stage"] for t in court.run(5)["targets"]}, {"hold"})
        court.press("mission")
        after = court.run(0.1)["soccer"]
        self.assertEqual(after["score"], before["score"])
        self.assertAlmostEqual(after["time_s"], before["time_s"]+0.1, places=3)
        self.assertNotIn("ready", {t["stage"] for t in court.last["targets"]})

    def test_an_interrupted_crossing_cannot_score_when_play_resumes_behind_the_goal(self):
        for newer in (False, True):
            for gap in ("hold", "return", "missing aircraft", "missing request", "slow sample", "timeout"):
                with self.subTest(newer=newer, gap=gap):
                    court = self.court(newer=newer)
                    if newer:
                        court.scoreboard = {"score": [0, 0]}
                    self.kick_off(court)
                    for x in (6.1, 6.5):
                        court.p[0] = [x, 0, 3]
                        court.ask()
                    if gap in ("hold", "return"):
                        court.press(gap)
                        court.ask()
                        court.press("mission")
                    elif gap == "missing aircraft":
                        self.assertNotIn("soccer", court.ask(count=9))
                    elif gap == "missing request":
                        court.request += 1
                    elif gap == "timeout":
                        with self.assertRaises(ValueError):
                            court.ask(.5, interval=2.01)
                    court.p[0, 0] = 6.9
                    if gap == "slow sample":
                        court.ask(.5, interval=1.0)
                    else:
                        court.ask()
                    court.p[0, 0] = 7.0
                    state = court.ask()["soccer"]
                    self.assertEqual(state["score"], [0, 0])
                    self.assertEqual(state["offside"], [False, False])
                    self.assertEqual(state["penalties"], [0, 0])

    def test_set_clock_uses_unclamped_sample_intervals(self):
        for newer in (False, True):
            with self.subTest(newer=newer):
                court = self.court(newer=newer)
                if newer:
                    court.scoreboard = {"score": [1, 2]}
                self.kick_off(court)
                for _ in range(287):
                    state = court.ask(.5, interval=.625)["soccer"]
                self.assertEqual(state["time_s"], 179.375)
                self.assertFalse(state["over"])
                if newer:
                    court.scoreboard = {"score": [2, 2]}
                last = court.ask(.5, interval=.625)["soccer"]
                self.assertEqual(last["time_s"], 180.0)
                self.assertTrue(last["over"])
                self.assertEqual(last["score"], [int(newer), 0])

    def test_confirmed_goal_sends_the_team_home_even_if_the_crossing_was_missed(self):
        for team, sign in enumerate((1, -1)):
            with self.subTest(team=team):
                court = self.court(newer=True)
                court.scoreboard = {"score": [2, 1]}
                self.kick_off(court)
                striker = 5*team
                for x in (5.6, 6.1, 6.5):
                    court.p[striker] = [sign*x, 0, 3]
                    court.ask()
                court.request += 1
                court.p[striker, 0] = sign*6.9
                self.assertFalse(court.ask()["soccer"]["offside"][team])
                court.scoreboard["score"][team] += 1
                goal = court.ask()
                self.assertEqual(goal["soccer"]["score"][team], 1)
                self.assertEqual(goal["soccer"]["offside"], [team == 0, team == 1])
                self.assertEqual(goal["targets"][striker]["stage"], "retreat")
                court.p[striker] = [sign*6.9, 1, 3]
                court.ask()
                for x, offside in ((-.2, True), (-.21, False)):
                    court.p[striker, 0] = sign*x
                    self.assertEqual(court.ask()["soccer"]["offside"][team], offside)

    def test_a_moving_goal_can_confirm_a_score_before_the_fixed_ring_is_cleared(self):
        court = self.court(newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        for x in (6.1, 6.5):
            court.p[[0, 5]] = [[x, 0, 3], [-x, 0, 3]]
            court.ask()
        court.scoreboard["score"] = [1, 1]
        court.p[[0, 5], 0] = [6.77, -6.77]
        self.assertEqual(court.ask()["soccer"]["offside"], [True, True])
        court.p[[0, 5], 0] = [6.9, -6.9]
        self.assertEqual(court.ask()["soccer"]["penalties"], [0, 0])
        for x, y in ((6.9, 1), (6.1, 1), (6.1, 0), (6.9, 0)):
            court.p[[0, 5]] = [[x, y, 3], [-x, y, 3]]
            result = court.ask()["soccer"]
        self.assertEqual(result["penalties"], [1, 1])
        self.assertEqual(result["score"], [1, 1])

    def test_confirmed_goal_after_a_near_miss_is_not_an_offside_penalty(self):
        court = self.court(newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        # A 12.5 cm miss triggers the bridge's conservative retreat but no goal in the game.
        for x, y in ((6.1, .125), (6.9, .125), (6.9, 1), (6.1, 1), (6.1, 0), (6.5, 0)):
            court.p[[0, 5]] = [[x, y, 3], [-x, y, 3]]
            court.ask()
        self.assertEqual(court.last["soccer"]["offside"], [True, True])
        court.p[[0, 5], 0] = [6.9, -6.9]
        court.scoreboard["score"] = [1, 1]
        state = court.ask()["soccer"]
        self.assertEqual(state["score"], [1, 1])
        self.assertEqual(state["penalties"], [0, 0])
        self.assertEqual(state["offside"], [True, True])

    def test_displaced_ring_can_confirm_the_same_passage_later(self):
        for count in (9, 10):
            for extra in ((), (6.81, 6.82), (6.81,)*20):
                with self.subTest(count=count, extra=len(extra)):
                    self.check_displaced_ring(count, extra)

    def check_displaced_ring(self, count, extra):
        court = self.court(newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        for x, y in ((6.1, .125), (6.9, .125), (6.9, 1), (6.1, 1), (6.1, 0), (6.5, 0), (6.8, 0)):
            court.p[[0, 5]] = [[x, y, 3], [-x, -y, 3]]
            court.ask()
        # At 6.80 the bridge has cleared its nominal plane. The game needs 6.84.
        for x in extra:
            court.p[[0, 5], 0] = [x, -x]
            court.ask()
        court.p[[0, 5], 0] = [6.9, -6.9]
        court.scoreboard["score"] = [1, 1]
        court.ask(count=count)
        court.scoreboard = {}
        state = court.ask()["soccer"]
        self.assertEqual(state["score"], [1, 1])
        self.assertEqual(state["penalties"], [0, 0])
        self.assertEqual(state["offside"], [True, True])

    def test_later_attack_does_not_erase_a_previous_offside_foul(self):
        court = self.court(newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        for _ in range(2):
            court.p[0] = [6.1, 0, 3]
            court.ask()
            court.p[0, 0] = 6.9
            court.scoreboard["score"] = [1, 0]
            court.ask()
            for x in (6.9, 6.1):
                court.p[0] = [x, 1, 3]
                court.ask()
        self.assertEqual(court.last["soccer"]["penalties"], [1, 0])
        court.p[0] = [-.3, 1, 3]
        court.ask()
        court.p[0] = [6.1, 0, 3]
        court.ask()
        court.p[0, 0] = 6.9
        court.scoreboard["score"] = [2, 0]
        self.assertEqual(court.ask()["soccer"]["penalties"], [1, 0])

    def test_confirmed_goal_does_not_erase_a_defenders_own_ring_penalty(self):
        court = self.court(newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        for x in (-7, -6.6):
            court.p[1] = [x, 0, 3]
            court.ask()
        self.assertEqual(court.last["soccer"]["penalties"], [1, 0])
        court.scoreboard["score"] = [1, 0]
        self.assertEqual(court.ask()["soccer"]["penalties"], [1, 0])

    def test_partial_ready_sample_establishes_the_pre_set_score(self):
        court = self.court(newer=True)
        court.ask(.5)
        court.scoreboard = {"score": [2, 3]}
        court.ask(.5, count=9)
        court.scoreboard = {}
        for _ in range(18):
            court.ask(.5)
        court.p[:, 2] = 1.3
        self.assertIn("Kick-off", court.ask(.5)["notice"])
        court.scoreboard = {"score": [2, 4]}
        self.assertEqual(court.ask()["soccer"]["score"], [0, 1])

    def test_missing_aircraft_does_not_discard_the_last_confirmed_score(self):
        court = self.court(newer=True)
        court.scoreboard = {"score": [2, 3]}
        self.kick_off(court)
        court.p[0] = [6.9, 0, 3]
        court.scoreboard["score"] = [3, 4]
        self.assertNotIn("soccer", court.ask(count=9))
        court.scoreboard = {}
        resumed = court.ask()
        self.assertEqual(resumed["soccer"]["score"], [1, 1])
        self.assertEqual(resumed["soccer"]["offside"], [True, False])
        self.assertEqual(resumed["targets"][0]["stage"], "retreat")
        court.scoreboard = {"score": [3, 4]}
        self.assertEqual(court.ask()["soccer"]["score"], [1, 1])

    def test_ten_seconds_of_ready_time_do_not_round_down_to_an_extra_tick(self):
        for step, interval in ((.1, None), (.2, .2), (.5, .625), (.5, 2.0)):
            with self.subTest(step=step, interval=interval):
                court = self.court()
                for _ in range(round(10/(interval or step))-1):
                    answer = court.ask(step, interval=interval)
                self.assertEqual(answer["targets"][0]["stage"], "ready")
                answer = court.ask(step, interval=interval)
                self.assertEqual(answer["targets"][0]["stage"], "launch")
                self.assertEqual(answer["soccer"]["time_s"], 0.0)

    def test_reset_is_not_a_pause_if_a_drone_leaves_the_pad_before_auto(self):
        court = self.court(newer=True)
        court.scoreboard = {"score": [3, 0]}
        self.kick_off(court)
        court.scoreboard = {"score": [4, 1]}
        self.assertEqual(court.ask()["soccer"]["score"], [1, 1])
        court.press("hold")
        court.scoreboard = {"score": [0, 0]}
        court.p[:] = PADS
        court.ask(**{str(i): {"autonomous": False} for i in range(10)})
        court.p[0, 2] = 1.2
        court.press("mission")
        answer = court.ask()
        self.assertEqual(answer["soccer"]["time_s"], -9.9)
        self.assertEqual(answer["soccer"]["score"], [0, 0])
        self.assertEqual({t["stage"] for t in answer["targets"]}, {"ready"})

    def test_auto_after_a_missing_reset_sample_checks_the_first_complete_roster(self):
        for newer in (False, True):
            for reset in (False, True):
                with self.subTest(newer=newer, reset=reset):
                    court = self.court(newer=newer)
                    if newer:
                        court.scoreboard = {"score": [0, 0]}
                    self.kick_off(court)
                    court.ask(.5)
                    court.press("hold")
                    court.request += 1  # Lost HOLD sample. Only the pad positions can distinguish RESET.
                    if reset:
                        court.p[:] = PADS
                    court.press("mission")
                    for count in (1, 9):
                        self.assertNotIn("soccer", court.ask(count=count))
                    answer = court.ask()
                    self.assertEqual(answer["soccer"]["time_s"], -9.9 if reset else .6)
                    if reset:
                        self.assertEqual({t["stage"] for t in answer["targets"]}, {"ready"})
                        self.assertEqual({t["target_m"][2] for t in answer["targets"]}, {.25})
                    self.assertEqual(court.ask()["soccer"]["time_s"], -9.8 if reset else .7)

    def test_pad_reset_discards_airborne_recovery_targets_before_auto(self):
        for newer in (False, True):
            with self.subTest(newer=newer):
                court = self.court(newer=newer)
                court.p[:, 2] = 2.8
                court.p[:, 0] *= .4
                self.assertEqual(court.ask()["targets"][1]["stage"], "hold")
                court.press("hold")
                court.p[:] = PADS
                manual = {str(i): {"autonomous": False} for i in range(10)} if newer else {}
                court.ask(**manual)
                court.p[0, 2] = 1.2
                court.press("mission")
                self.assertEqual(court.ask(count=9)["targets"][1]["stage"], "takeoff")
                answer = court.ask()
                self.assertEqual(answer["soccer"]["time_s"], -9.9)
                self.assertEqual({t["stage"] for t in answer["targets"]}, {"ready"})

    def test_legacy_judgement_stops_at_the_whistle_inside_the_last_step(self):
        for extra_time, goals in ((0, 1), (.1, 1), (.25, 0)):
            with self.subTest(seconds_past_the_whistle=extra_time):
                court = self.court()
                self.kick_off(court)
                for _ in range(357):
                    court.ask(.5)
                court.p[0] = [6.1, 0, 3]
                court.ask(.5)
                if extra_time:
                    court.ask(extra_time)
                court.p[0] = [6.5, 0, 3]
                court.ask(.5)
                court.p[0, 0] = 6.95
                result = court.ask(.5)["soccer"]
                self.assertTrue(result["over"])
                self.assertEqual(result["score"], [goals, 0])

    def test_a_person_who_takes_an_aircraft_is_noticed(self):
        court = self.court(person=(0, lambda t: [-6.5, 0, 0.2] if t < 16 else [0, 2, 2.5]))
        court.run(30)
        self.assertEqual(court.last["soccer"]["hand_flown"], [0])
        self.assertEqual(self.court().run(30)["soccer"]["hand_flown"], [])

    def test_the_game_can_say_who_flies_by_hand(self):
        court = self.court()
        for _ in range(3):
            court.ask(**{str(i): {"autonomous": i != 3} for i in range(10)})
        self.assertEqual(court.last["soccer"]["hand_flown"], [3])

    def test_opponents_get_stronger_after_a_loss_and_weaker_after_a_win(self):
        rival = soccer.Rival(self.memory, top=9)
        start = rival.level
        rival.record(3, 1)
        self.assertEqual(rival.level, start+1)
        self.assertEqual(soccer.Rival(self.memory, top=9).level, start+1, "remembered after a restart")
        rival.record(0, 5)
        self.assertEqual(rival.level, start-1)
        rival.record(2, 2)
        self.assertEqual(rival.level, start-1)
        for _ in range(20):
            rival.record(9, 0)
        self.assertEqual(rival.level, 9)
        self.memory.write_text("{broken", encoding="utf-8")
        self.assertEqual(soccer.Rival(self.memory, top=9).level, start)

    def test_only_sets_against_a_person_change_the_opponent(self):
        start = soccer.Rival(self.memory, top=9).level
        self.court().run(210)
        self.assertFalse(self.memory.exists())
        court = self.court(person=(0, lambda t: PADS[0]))  # never leaves the pad, so the red team wins
        court.run(210)
        result = json.loads(self.memory.read_text(encoding="utf-8"))
        self.assertLess(result["level"], start)
        self.assertEqual(len(result["sets"]), 1)

    def test_the_scoreboard_of_the_game_decides_the_next_opponent(self):
        start = soccer.Rival(self.memory, top=len(LEVELS)-1).level
        court = self.court(person=(0, lambda t: PADS[0]), newer=True)  # on its pad: by its own count red wins
        court.scoreboard = {"score": [2, 0]}  # from before kick-off, not part of the set

        def play(answer):
            if answer["soccer"]["time_s"] > 30:
                court.scoreboard = {"score": [5, 1]}
        court.run(210, play)
        result = json.loads(self.memory.read_text(encoding="utf-8"))
        self.assertEqual(result, {"level": start+1, "sets": [[start, 3, 1]]})
        self.assertEqual(court.last["soccer"]["score"], [3, 1])

    def test_late_scoreboard_tracks_new_goals_and_freezes_through_missing_samples(self):
        court = self.court(newer=True)
        self.kick_off(court)
        court.scoreboard = {"score": [3, 2]}
        self.assertEqual(court.ask()["soccer"]["score"], [0, 0])
        # An unconfirmed near miss must not change our count once the board is available.
        court.scoreboard = {}
        for x in (6.1, 6.5, 6.9):
            court.p[0] = [x, .125, 3]
            state = court.ask()["soccer"]
        self.assertEqual(state["score"], [0, 0])
        court.p[5] = [-6.9, 1, 3]
        court.scoreboard = {"score": [3, 3]}
        result = court.ask()
        self.assertEqual(result["soccer"]["score"], [0, 1])
        self.assertEqual(result["targets"][5]["stage"], "retreat")

    def test_late_scoreboard_limits_prior_estimates_to_observed_totals(self):
        court = self.court(newer=True)
        self.kick_off(court)
        for x in (6.1, 6.5, 6.9):
            court.p[[0, 5]] = [[x, 0, 3], [-x, .125, 3]]
            state = court.ask()["soccer"]
        self.assertEqual(state["score"], [1, 1])
        court.scoreboard = {"score": [3, 0]}
        self.assertEqual(court.ask()["soccer"]["score"], [1, 0])
        court.scoreboard = {"score": [3, 1]}
        self.assertEqual(court.ask()["soccer"]["score"], [1, 1])

    def test_only_goals_during_active_play_count_towards_the_opponent_level(self):
        for mode in ("hold", "return"):
            with self.subTest(mode=mode):
                court = self.court(person=(1, lambda t: PADS[1]), newer=True)
                court.scoreboard = {"score": [3, 2]}
                self.kick_off(court)
                court.scoreboard = {"score": [4, 2]}
                for _ in range(30):
                    before = court.ask(.5, interval=2)["soccer"]
                court.press(mode)
                court.ask()
                court.scoreboard = {"score": [4, 4]}
                if mode == "hold":
                    court.p[5] = [-6.9, 0, 3]
                court.ask()
                court.press("mission")
                after = court.ask()["soccer"]
                self.assertEqual(after["score"], before["score"])
                self.assertEqual(after["offside"], [False, mode == "hold"])
                self.assertAlmostEqual(after["time_s"], before["time_s"]+.1)
                court.scoreboard = {"score": [5, 4]}
                self.assertEqual(court.ask()["soccer"]["score"], [2, 0])
                court.press("hold")
                court.scoreboard = {"score": [0, 0]}
                court.p[:] = PADS
                court.ask()
                self.assertEqual(court.bridge.rival.sets[-1], [before["rival_level"], 2, 0])

    def test_missing_score_sample_cannot_award_a_win_or_restart_the_set(self):
        court = self.court(person=(1, lambda t: PADS[1]), newer=True)
        court.scoreboard = {"score": [2, 0]}
        self.kick_off(court)
        for _ in range(124):
            court.ask(.5)
        for x in (6.1, 6.5):
            court.p[0] = [x, .125, 3]
            court.ask(.2)
        court.scoreboard = {}
        court.p[0, 0] = 6.9
        missing = court.ask(.2)["soccer"]
        court.scoreboard = {"score": [2, 0]}
        after = court.ask()["soccer"]
        self.assertEqual(after["time_s"], 62.7)
        self.assertEqual(missing["score"], [0, 0])
        self.assertEqual(after["score"], [0, 0])
        self.assertEqual(court.bridge.rival.sets, [])
        self.assertFalse(self.memory.exists())

    def test_invalid_rival_file_does_not_block_startup(self):
        for value in ('1e309', 'true', '"wrong"', 'null'):
            with self.subTest(level=value):
                data = '{"level":'+value+',"sets":[]}'
                self.memory.write_text(data, encoding="utf-8")
                rival = self.court().bridge.rival
                self.assertEqual(rival.level, rival.top//3)
                self.assertEqual(rival.sets, [])
                self.assertEqual(self.memory.read_text(encoding="utf-8"), data)

    def test_a_set_broken_off_after_a_minute_still_counts(self):
        for seconds, sets in ((40, 0), (90, 1)):
            court = self.court(person=(0, lambda t: PADS[0]))
            court.run(seconds)
            court.p, court.v = PADS.copy(), np.zeros((10, 3))  # RESET
            court.press("hold")
            court.run(1)
            court.press("mission")
            court.run(1)
            self.assertEqual(self.memory.exists(), bool(sets))

    def test_an_exact_minute_counts_even_with_fractional_steps(self):
        court = self.court(person=(0, lambda t: PADS[0]), newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        court.scoreboard = {"score": [1, 0]}
        for _ in range(150):
            state = court.ask(.4)["soccer"]
        self.assertEqual(state["time_s"], 60.0)
        court.press("hold")
        court.p[:] = PADS
        court.scoreboard = {"score": [0, 0]}
        court.ask()
        court.ask()
        self.assertEqual(court.bridge.rival.sets, [[state["rival_level"], 1, 0]])

    def test_unwritable_opponent_memory_does_not_repeat_a_win_or_block_the_next_set(self):
        self.memory.mkdir()
        court = self.court(person=(0, lambda t: PADS[0]), newer=True)
        court.scoreboard = {"score": [0, 0]}
        self.kick_off(court)
        rival = court.bridge.rival
        level = rival.level
        court.scoreboard = {"score": [1, 0]}
        for _ in range(125):
            court.ask(.5)
        court.p[:] = PADS
        court.press("hold")
        court.scoreboard = {"score": [0, 0]}
        reset = court.ask()
        court.press("mission")
        next_set = [court.ask() for _ in range(4)]
        self.assertIn("not saved", reset.get("notice", "").lower())
        self.assertFalse(any("notice" in reply for reply in next_set))
        self.assertEqual(list(self.memory.parent.iterdir()), [self.memory])
        self.assertEqual([reply["soccer"]["time_s"] for reply in next_set], [-9.9, -9.8, -9.7, -9.6])
        self.assertEqual(rival.level, level)
        self.assertEqual(rival.sets, [])

    def test_an_aircraft_pushed_off_its_pad_while_landing_goes_round_and_lands_again(self):
        court = self.court()
        court.run(10+15+180+50)
        for press in (None, "return"):  # after a set, and with the RETURN button
            if press:
                court.press(press)
                court.run(1)
            court.p[9], court.v[9] = [7.4, -1.0, 0.45], 0  # measured on Windows: behind its parked neighbours
            target = court.ask()["targets"][9]
            self.assertEqual(target["stage"], "return-altitude")
            self.assertGreater(target["target_m"][2], court.p[9, 2])
            court.run(60)
            self.assertLess(np.linalg.norm(court.p[9]-PADS[9]), 0.35)
            self.assertEqual(court.last["targets"][9]["stage"], "return-land")

    def test_the_next_set_starts_even_if_the_person_landed_elsewhere(self):
        court = self.court(person=(0, lambda t: [-6.5, 0, 0.2] if t < 16 else [1, 1, 0.2]))
        court.run(10+15+180+50)
        self.assertTrue(court.last["soccer"]["over"])
        court.person = None  # AUTO gives every aircraft back to SDACS
        court.press("mission")
        self.assertFalse(court.run(1)["soccer"]["over"])
        court.run(30)
        self.assertEqual({t["stage"] for t in court.last["targets"]} & {"ready", "launch", "return-land"}, set())

    def test_the_patrol_drill_is_still_there(self):
        court = Court(GuidanceBridge(REPO, play="patrol"))
        court.press("mission")
        self.assertIn("patrol", {t["stage"] for t in court.run(12)["targets"]})


if __name__ == "__main__":
    unittest.main(verbosity=2)
