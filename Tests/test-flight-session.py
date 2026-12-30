"""Internal analyzer fixtures only; no joystick or real recording is written."""
import importlib.util
import io
import json
import pathlib
import unittest

spec=importlib.util.spec_from_file_location('flight_analysis',pathlib.Path(__file__).with_name('analyze-flight-session.py'))
module=importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def fixture():
    result=[]
    for i in range(100):
        z=.2 if i<10 or i>70 else 1.
        result.append(dict(selected=0,source_sha256='internal-math-fixture',wall_s=i*.05,
                           radio_connected=True,radio_enabled=True,aircraft=[dict(id=0,position_m=[0,0,z],speed_mps=0,
                           throttle=.0 if z<.3 else .5,tilt_deg=0,armed=i<90,input_source='USB',autonomous=False,flight_mode='ANGLE')]))
    return result


class Tests(unittest.TestCase):
    def test_takeoff_hover_landing(self):
        result=module.analyze(fixture())
        self.assertTrue(result['takeoff_landing_pass'])
        self.assertTrue(result['usb_hover_observed'])

    def test_airborne_recording_and_handoff_do_not_prove_takeoff(self):
        for scenario in ('late_start','auto','gap','unarmed','selection'):
            with self.subTest(scenario=scenario):
                rows=fixture()
                if scenario=='late_start':
                    rows=rows[20:]
                elif scenario=='gap':
                    for row in rows[10:]:row['wall_s']+=10
                else:
                    for row in rows[1:20]:
                        if scenario=='auto':row['aircraft'][0]['autonomous']=True
                        if scenario=='unarmed':row['aircraft'][0]['armed']=False
                        if scenario=='selection':row['selected']=1
                result=module.analyze(rows)
                self.assertTrue(result['usb_hover_observed'])
                self.assertFalse(result['usb_takeoff_observed'])
                self.assertFalse(result['takeoff_landing_pass'])

    def test_takeoff_can_climb_slowly_through_the_height_threshold(self):
        rows=fixture()
        for i,row in enumerate(rows[:16]):
            row['aircraft'][0]['position_m'][2]=.2+i*.016
        self.assertTrue(module.analyze(rows)['takeoff_landing_pass'])

    def test_no_takeoff_from_idle_or_fixture_or_autonomy(self):
        for condition in ('idle','fixture','auto'):
            rows=fixture()
            for r in rows:
                if condition=='idle':r['aircraft'][0]['position_m'][2]=.2
                if condition=='fixture':r['aircraft'][0]['input_source']='VERIFICATION_FIXTURE'
                if condition=='auto':r['aircraft'][0]['autonomous']=True
            self.assertFalse(module.analyze(rows)['takeoff_landing_pass'])

    def test_loss_in_air_is_not_controlled_landing(self):
        rows=fixture()
        for r in rows[45:]:r['radio_enabled']=False
        result=module.analyze(rows)
        self.assertTrue(result['usb_takeoff_observed'])
        self.assertFalse(result['uninterrupted_usb_landing_observed'])

    def test_long_gap_breaks_continuity(self):
        rows=fixture()
        for r in rows[45:]:r['wall_s']+=1
        self.assertFalse(module.analyze(rows)['uninterrupted_usb_landing_observed'])

    def test_new_attempt_after_stationary_disarm_keeps_session_warning(self):
        for failure in ('lost','disarmed','auto','gap'):
            with self.subTest(failure=failure):
                rows=fixture()
                if failure=='lost':rows[45]['radio_connected']=False
                if failure=='disarmed':rows[45]['aircraft'][0]['armed']=False
                if failure=='auto':rows[45]['aircraft'][0]['autonomous']=True
                if failure=='gap':
                    for row in rows[45:]:row['wall_s']+=.6
                self.assertFalse(module.analyze(rows)['takeoff_landing_pass'])
                retry=fixture()
                for row in retry:row['wall_s']+=rows[-1]['wall_s']+.05
                result=module.analyze(rows+retry)
                self.assertTrue(result['takeoff_landing_pass'])
                self.assertTrue(result['radio_or_sampling_interrupted'])
                retry[55]['radio_connected']=False
                self.assertFalse(module.analyze(rows+retry)['takeoff_landing_pass'])

    def test_interrupted_attempt_requires_ground_stop_before_retry(self):
        rows=fixture()[:90]
        rows[45]['radio_connected']=False
        retry=fixture()
        for row in retry:row['wall_s']+=4.5
        self.assertFalse(module.analyze(rows+retry)['takeoff_landing_pass'])
        retry[0]['aircraft'][0].update(armed=False,speed_mps=3.)
        self.assertFalse(module.analyze(rows+retry)['takeoff_landing_pass'])
        retry[0]['aircraft'][0]['speed_mps']=0.
        self.assertTrue(module.analyze(rows+retry)['takeoff_landing_pass'])

    def test_duration_requires_both_endpoints_in_the_air(self):
        rows=fixture()
        for row in rows[40:71]:
            row['aircraft'][0]['position_m'][2]=.2
        result=module.analyze(rows)
        self.assertEqual(result['longest_usb_airborne_s'],1.45)
        self.assertEqual(result['longest_usb_hover_s'],1.45)
        self.assertFalse(result['takeoff_landing_pass'])
        rows[40]['aircraft'][0]['position_m'][2]=1
        self.assertTrue(module.analyze(rows)['takeoff_landing_pass'])

    def test_exact_gap_limit_is_continuous(self):
        for origin in (0.,16783572.966827601):
            with self.subTest(origin=origin):
                rows=fixture()
                for i,row in enumerate(rows):
                    row['wall_s']=origin+i*.15
                self.assertTrue(module.analyze(rows)['takeoff_landing_pass'])
                for row in rows[50:]:
                    row['wall_s']+=.000001
                self.assertFalse(module.analyze(rows)['takeoff_landing_pass'])

    def test_different_pilot_or_motor_stop_breaks_the_attempt(self):
        for field in ('selection','disarm','autonomous'):
            with self.subTest(field=field):
                rows=fixture()
                if field=='selection':
                    rows[45]['selected']=1
                elif field=='disarm':
                    rows[45]['aircraft'][0]['armed']=False
                else:
                    rows[45]['aircraft'][0]['autonomous']=True
                result=module.analyze(rows)
                self.assertFalse(result['uninterrupted_usb_landing_observed'])
                self.assertFalse(result['takeoff_landing_pass'])

    def test_cannot_reuse_a_landing_for_a_later_flight(self):
        rows=fixture()
        for row in rows[75:90]:
            row['aircraft'][0]['position_m'][2]=1.
        self.assertFalse(module.analyze(rows)['takeoff_landing_pass'])

    def test_later_flight_without_usb_cannot_reuse_an_earlier_landing(self):
        for source in ('KEYBOARD','AUTO'):
            with self.subTest(source=source):
                rows=fixture()
                for row in rows[74:]:
                    drone=row['aircraft'][0]
                    drone.update(input_source=source,autonomous=source=='AUTO')
                    row['radio_enabled']=False
                for row in rows[76:89]:
                    row['aircraft'][0]['position_m'][2]=1.
                result=module.analyze(rows)
                self.assertTrue(result['usb_takeoff_observed'])
                self.assertTrue(result['final_disarmed'])
                self.assertFalse(result['uninterrupted_usb_landing_observed'])
                self.assertFalse(result['takeoff_landing_pass'])

    def test_disabling_radio_on_ground_does_not_erase_the_landing(self):
        rows=fixture()
        for row in rows[90:]:
            row['radio_enabled']=False
            row['aircraft'][0]['input_source']='KEYBOARD'
        self.assertTrue(module.analyze(rows)['takeoff_landing_pass'])

    def test_recording_boundaries_and_old_format(self):
        rows=fixture()
        self.assertTrue(module.analyze(rows)['takeoff_landing_pass'])
        for row in rows:row['event']='sample'
        rows[0]['event']='start'
        self.assertFalse(module.analyze(rows)['takeoff_landing_pass'])
        rows[-1]['event']='stop'
        self.assertTrue(module.analyze(rows)['takeoff_landing_pass'])
        rows[50]['event']='start'
        with self.assertRaises(ValueError):module.analyze(rows)

    def test_partial_last_write_reports_only_intact_samples(self):
        rows=fixture()
        for row in rows:row['event']='sample'
        rows[0]['event']='start'
        rows[-1]['event']='stop'
        body=b'\xef\xbb\xbf'+b''.join(json.dumps(row).encode()+b'\n' for row in rows[:-1])
        stop=json.dumps(rows[-1]).encode()
        for tail in (stop[:40],stop[:-1],b'{"event":"sample","hud_id":"\xed\x9b',
                     b'{"armed":fal',b'{"speed_mps":0.',b'{"wall_s":1e-'):
            with self.subTest(tail=tail):
                result=module.analyze_stream(io.BytesIO(body+tail))
                self.assertEqual(result['samples'],99)
                self.assertEqual(result['incomplete_last_line'],100)
                self.assertTrue(result['uninterrupted_usb_landing_observed'])
                self.assertFalse(result['recording_complete'])
                self.assertFalse(result['takeoff_landing_pass'])
        for ending in (b'',b'\n',b'\r\n'):
            result=module.analyze_stream(io.BytesIO(body+stop+ending))
            self.assertNotIn('incomplete_last_line',result)
            self.assertTrue(result['takeoff_landing_pass'])

    def test_partial_read_does_not_skip_corrupt_rows_or_merge_recordings(self):
        first=fixture()[0]
        start=json.dumps(dict(first,event='start')).encode()+b'\n'
        stop=json.dumps(dict(first,event='stop')).encode()+b'\n'
        legacy=json.dumps(first).encode()+b'\n'
        broken=b'{"event":"samp'
        for data in (broken,start+broken+b'\n',start+broken+b'\n'+stop,
                     start+stop+broken,legacy+broken,start+b'garbage',start+b'[]',
                     start+b'{"event":wrong}',start+b'{"event":"\xff"}'):
            with self.subTest(size=len(data)):
                with self.assertRaises(ValueError):module.analyze_stream(io.BytesIO(data))

    def test_invalid_numeric_data_cannot_certify_usb_flight(self):
        for field,bad in (('selected',False),('selected',.0),('selected',10),('id',False),
                          ('wall_s',False),('speed_mps',-1),('tilt_deg',-3),('tilt_deg',181),
                          ('position_m',[0,0,True]),('position_m','001'),('throttle',-1),('throttle',2)):
            with self.subTest(field=field,bad=bad):
                rows=fixture()
                row=rows[0] if field=='wall_s' else rows[30]
                target=row if field in row else row['aircraft'][0]
                target[field]=bad
                with self.assertRaises(ValueError):module.analyze(rows)

    def test_team_display_ids_match_the_selected_aircraft(self):
        for slot in range(10):
            with self.subTest(slot=slot):
                rows=fixture()
                for row in rows:
                    row['selected']=row['aircraft'][0]['id']=slot
                expected=('IW' if slot<5 else 'WG')+f'-{slot%5+1:02d}'
                result=module.analyze(rows)
                self.assertEqual(result['aircraft'],slot+1)
                self.assertEqual(result['hud_id'],expected)
                for row in rows:row['aircraft'][0]['hud_id']=expected
                self.assertEqual(module.analyze(rows)['hud_id'],expected)
                rows[-1]['aircraft'][0]['hud_id']='IW-06'
                with self.assertRaises(ValueError):module.analyze(rows)

    def test_scoreboard_keeps_observed_changes_and_legacy_recordings(self):
        rows=fixture()
        self.assertIsNone(module.analyze(rows)['scoreboard'])
        for i,row in enumerate(rows):
            row.update(set_number=0,score=[int(i>=42)+int(i>=72),0],
                       penalties=[int(i>=86),0],offside=[42<=i<62 or i>=72,False])
        board=module.analyze(rows)['scoreboard']
        self.assertEqual([e['sample'] for e in board],[1,43,63,73,87])
        self.assertEqual([e['score'][0] for e in board],[0,1,1,2,2])
        self.assertEqual([e['offside'][0] for e in board],[False,True,False,True,True])
        self.assertEqual(board[-1]['penalties'],[1,0])
        for key,bad in (('score',[0]),('penalties',[-1,0]),('offside',[0,1]),('set_number',True)):
            with self.subTest(key=key):
                previous=rows[4][key]
                rows[4][key]=bad
                with self.assertRaises(ValueError):module.analyze(rows)
                rows[4][key]=previous
        del rows[30]['score']
        with self.assertRaises(ValueError):module.analyze(rows)

    def test_timing_uses_recorded_interval_and_rejects_reversed_ledgers(self):
        rows=fixture()
        for n,row in enumerate(rows):
            row['timing']=dict(game_s=100+n*.05,physics_budget_s=95+n*.04,
                               dropped_physics_s=5+n*.01,limited_frames=30+n)
        measured=module.analyze(rows)['timing']
        self.assertEqual(measured['game_s'],4.95)
        self.assertEqual(measured['physics_budget_s'],3.96)
        self.assertEqual(measured['dropped_physics_s'],.99)
        self.assertEqual(measured['limited_frames'],99)
        rows[50]['timing']['physics_budget_s']=0.
        with self.assertRaises(ValueError):module.analyze(rows)

    def test_invalid_time_and_mixed_build_rejected(self):
        for change in ('time','build','nan'):
            rows=fixture()
            if change=='time':rows[30]['wall_s']=-1
            if change=='build':rows[30]['source_sha256']='other'
            if change=='nan':rows[30]['aircraft'][0]['position_m'][2]=float('nan')
            with self.assertRaises(ValueError):module.analyze(rows)


if __name__=='__main__':unittest.main(verbosity=2)
