"""Summarize actual UE flight recordings; never generates or replays USB input."""
import argparse
import json
import math
from pathlib import Path


CLOCK_EPSILON_S=1e-9
MIN_FLIGHT_S=1.5


def recording_complete(records):
    if not any('event' in row for row in records):
        return None
    if any(row.get('event')!='sample' for row in records[1:-1]):
        raise ValueError('Unexpected event inside flight recording')
    return records[0].get('event')=='start' and records[-1].get('event')=='stop'


def timing_summary(records):
    """F6 counters include time before recording started. Measure only the recorded interval."""
    if not any('timing' in row for row in records):
        return None
    fields=('game_s','physics_budget_s','dropped_physics_s','limited_frames')
    first=previous=None
    for row in records:
        timing=row.get('timing')
        if not isinstance(timing,dict):
            raise ValueError('Missing timing ledger')
        current={}
        for name in fields:
            value=timing.get(name)
            if type(value) not in (float,int) or not math.isfinite(value) or value<0:
                raise ValueError('Invalid timing counter: '+name)
            if previous and value<previous[name]:
                raise ValueError('Timing counter went backwards: '+name)
            current[name]=value
        if not float(current['limited_frames']).is_integer():
            raise ValueError('Invalid limited frame count')
        first=first or current
        previous=current
    return {name:round(previous[name]-first[name],6) for name in fields}


def scoreboard_changes(records):
    """List observed changes, including resets. A missing legacy scoreboard is not a 0-0 draw."""
    fields=('score','penalties','offside')
    if not any('score' in row or 'offside' in row or 'penalties' in row for row in records):
        return None
    changes=[]
    previous=None
    for number,row in enumerate(records,1):
        current=dict(set_number=row.get('set_number'))
        if type(current['set_number']) is not int or current['set_number']<0:
            raise ValueError('Invalid set number')
        for field in fields:
            values=row.get(field)
            kind=bool if field=='offside' else int
            if (not isinstance(values,list) or len(values)!=2
                    or any(type(value) is not kind or value<0 for value in values)):
                raise ValueError('Invalid team values: '+field)
            current[field]=values
        if current!=previous:
            changes.append(dict(sample=number,wall_s=row['wall_s'],**current))
            previous=current
    return changes


def hud_id(index):
    if type(index) is not int or not 0<=index<10:
        raise ValueError('Invalid aircraft index')
    team='IW' if index<5 else 'WG'
    return f'{team}-{index%5+1:02d}'


def flight_sample(row,selected):
    matches=[a for a in row['aircraft'] if a['id']==selected]
    if len(matches)!=1:
        raise ValueError('Selected aircraft is missing or duplicated')
    drone=matches[0]
    if 'hud_id' in drone and drone['hud_id']!=hud_id(selected):
        raise ValueError('Selected aircraft does not match the HUD ID')
    z=float(drone['position_m'][2])
    speed=float(drone['speed_mps'])
    throttle=float(drone['throttle'])
    tilt=float(drone['tilt_deg'])
    if not all(math.isfinite(v) for v in (z,speed,throttle,tilt)):
        raise ValueError('Invalid body state')
    usb=(row['selected']==selected and row['radio_connected'] is True and row['radio_enabled'] is True
         and drone['input_source']=='USB' and drone['autonomous'] is False and drone['flight_mode']=='ANGLE')
    armed=drone['armed']
    if type(armed) is not bool:
        raise ValueError('Invalid arming status')
    flying=usb and armed and z>.45
    return dict(time=float(row['wall_s']),z=z,speed=speed,usb=usb,armed=armed,flying=flying,
                hovering=flying and z<2.0 and speed<.35 and tilt<7,
                down=usb and armed and z<.35 and speed<.25 and throttle<.1)


def analyze(records):
    if not records:
        raise ValueError('Recording is empty')
    selected=records[0]['selected']
    display_id=hud_id(selected)
    fingerprint=records[0]['source_sha256']
    complete=recording_complete(records)
    previous=None
    airborne_s=hover_s=longest_airborne=longest_hover=0.0
    in_flight=landed=interrupted=qualified=False
    ground_seen=takeoff=False
    max_altitude=None
    for row in records:
        if row['source_sha256']!=fingerprint:
            raise ValueError('Recording mixes source builds')
        sample=flight_sample(row,selected)
        gap=sample['time']-previous['time'] if previous else 0.
        if not math.isfinite(sample['time']) or gap<0:
            raise ValueError('Nonfinite or backwards recording time')
        if sample['usb']:
            max_altitude=sample['z'] if max_altitude is None else max(sample['z'],max_altitude)
        continuous=previous is not None and gap<=.15+CLOCK_EPSILON_S
        if not continuous or not sample['usb'] or not sample['armed']:
            ground_seen=False
            if in_flight:
                interrupted=True
                in_flight=qualified=False
        # Acquiring control in mid-air can prove hover, but cannot prove USB takeoff.
        if sample['usb'] and sample['armed'] and sample['z']<.35 and sample['speed']<.25:
            ground_seen=True
        # A gap belongs to a measured state only when both endpoints qualify.
        airborne_s=airborne_s+gap if continuous and previous['flying'] and sample['flying'] else 0.
        hover_s=hover_s+gap if continuous and previous['hovering'] and sample['hovering'] else 0.
        longest_airborne=max(longest_airborne,airborne_s)
        longest_hover=max(longest_hover,hover_s)
        if sample['flying']:
            in_flight=True
            landed=False
            if ground_seen and airborne_s>=MIN_FLIGHT_S-CLOCK_EPSILON_S:
                qualified=takeoff=True
        if in_flight and sample['down']:
            landed=qualified and not interrupted
            in_flight=qualified=False
        previous=sample
    result=dict(source_sha256=fingerprint,aircraft=selected+1,hud_id=display_id,samples=len(records),
                usb_takeoff_observed=takeoff,usb_hover_observed=longest_hover>=MIN_FLIGHT_S-CLOCK_EPSILON_S,
                uninterrupted_usb_landing_observed=landed,final_disarmed=not previous['armed'],
                longest_usb_airborne_s=round(longest_airborne,3),longest_usb_hover_s=round(longest_hover,3),
                max_usb_altitude_m=max_altitude,radio_or_sampling_interrupted=interrupted,
                recording_complete=complete,timing=timing_summary(records),scoreboard=scoreboard_changes(records),
                note='Game-state evidence. This does not measure USB-to-screen latency or authenticate hardware outside the recorder.')
    result['takeoff_landing_pass']=complete is not False and landed and result['final_disarmed']
    return result


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('recording',type=Path)
    args=parser.parse_args()
    rows=[json.loads(line) for line in args.recording.read_text(encoding='utf-8-sig').splitlines() if line.strip()]
    print(json.dumps(analyze(rows),ensure_ascii=False,indent=2))
