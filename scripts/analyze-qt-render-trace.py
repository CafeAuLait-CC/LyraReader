#!/usr/bin/env python3
"""Analyze an existing Qt scene trace. This tool never starts or controls a desktop.

Scene submission/queue callbacks provide no compositor presentation timestamp. Their
intervals and content associations are reported separately from unavailable presentation.
"""
import argparse
import importlib.util
import json
import math
from pathlib import Path
import stat
import sys

_spec = importlib.util.spec_from_file_location(
    'lyra_perf_trace', Path(__file__).with_name('measure-perf-trace.py'))
_common = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_common)
SOURCES = {'none', 'unattributed', 'page-raster', 'tile', 'partial-tile',
           'previous-tile', 'previous-raster', 'preview', 'history'}
STAGES = {'scene-queued', 'scene-submitted'}
MAX_LOG_BYTES = 64 * 1024 * 1024
MAX_EVENT_BYTES = 1024 * 1024


def integer(value, name, minimum=0, maximum=2**63-1):
    if type(value) is not int or not minimum <= value <= maximum:
        raise ValueError(f'{name} must be an integer in {minimum}..{maximum}')
    return value


def finite(value, name):
    if type(value) not in (int, float) or not math.isfinite(value) or value < 0:
        raise ValueError(f'{name} must be a finite, nonnegative time')
    return value


def load(log):
    info = log.stat()
    if not stat.S_ISREG(info.st_mode) or info.st_size > MAX_LOG_BYTES:
        raise ValueError('the trace must be a regular file no larger than 64 MiB')
    # Decode one bounded line at a time. Bound the retained JSON shape too; a small
    # file full of tiny arrays must not expand into an unbounded object graph.
    records, nodes, characters = [], 0, 0
    with log.open('rb') as source:
        count = 0
        while True:
            line = source.readline(MAX_EVENT_BYTES + len(_common.PREFIX) + 2)
            if not line:
                break
            if len(line) > MAX_EVENT_BYTES + len(_common.PREFIX) + int(line.endswith(b'\n')):
                raise ValueError('a trace line exceeds the 1 MiB event limit')
            line = line.decode('utf-8')
            if line.startswith(_common.PREFIX):
                count += 1
                if count > 100000:
                    raise ValueError('the trace exceeds 100,000 records; use a shorter capture')
                try:
                    record = _common.parse_record_line(line, include_excerpt=False)
                except RecursionError as error:
                    raise ValueError('trace JSON nesting is too deep') from error
                pending = [(record, 0)]
                while pending:
                    value, depth = pending.pop()
                    nodes += 1
                    if nodes > 2000000 or depth > 16:
                        raise ValueError('trace JSON exceeds the retained node/depth budget')
                    if isinstance(value, dict):
                        if len(value) > 128 or any(not isinstance(key, str) or len(key) > 128 for key in value):
                            raise ValueError('a trace object has too many fields')
                        characters += sum(len(key) for key in value)
                        pending.extend((child, depth+1) for child in value.values())
                    elif isinstance(value, list):
                        if len(value) > 4096:
                            raise ValueError('a trace array is too large')
                        pending.extend((child, depth+1) for child in value)
                    elif isinstance(value, str):
                        characters += len(value)
                        if len(value) > 2048 or characters > 8*1024*1024:
                            raise ValueError('trace strings exceed the bounded metadata budget')
                    if characters > 8*1024*1024:
                        raise ValueError('trace keys and values exceed the metadata budget')
                records.append(record)
    if not records:
        raise ValueError('trace contains no perf records')
    return records


def instance_id(record):
    instance = record.get('instance')
    if not isinstance(instance, str) or not instance or len(instance) > 128:
        raise ValueError('content/frame instance must be a nonempty, bounded string')
    return instance


def content_key(record):
    return instance_id(record), integer(record.get('content_seq'), 'content_seq', 1)


def check_zoom(value, name):
    # Older traces omit zoom; a standalone auxiliary can explicitly lack it.
    if value is not None and finite(value, name) <= 0:
        raise ValueError(f'{name} must be positive or unavailable')


def pair(value, name):
    if not isinstance(value, list) or len(value) != 2 or any(
            type(v) not in (int, float) or not math.isfinite(v) for v in value):
        raise ValueError(f'{name} requires two finite components')
    return value


def check_input(record):
    instance = instance_id(record)
    finite(record.get('time'), 'input.time')
    sequence = integer(record.get('input_seq'), 'input_seq', 1)
    pair(record.get('position'), 'input.position')
    integer(record.get('modifiers'), 'modifiers', 0, 2**32-1)
    integer(record.get('device_type'), 'device_type', 0, 2**31-1)
    if 'keyboard_active_before' in record and type(record['keyboard_active_before']) is not bool:
        raise ValueError('input keyboard focus must be a boolean when recorded')
    if 'pane_under_pointer' in record:
        if record['pane_under_pointer'] not in ('primary', 'secondary', 'unattributed'):
            raise ValueError('invalid input pane')
        if record['pane_under_pointer'] == 'unattributed' and record.get('zoom_before') is not None:
            raise ValueError('input outside both panes cannot claim a pane zoom')
    check_zoom(record.get('zoom_before'), 'zoom_before')
    return instance, sequence


def check_wheel(record):
    key = check_input(record)
    for name in ('pixel_delta', 'angle_delta'):
        delta = record.get(name)
        if not isinstance(delta, list) or len(delta) != 2:
            raise ValueError(f'{name} requires two integer components')
        for component in delta:
            integer(component, name, -2**31, 2**31-1)
    for name in ('phase', 'source'):
        integer(record.get(name), name, 0, 2**31-1)
    return key


def check_native_gesture(record):
    key = check_input(record)
    integer(record.get('gesture_type'), 'gesture_type', 0, 2**31-1)
    integer(record.get('finger_count'), 'finger_count', 0, 64)
    value = record.get('value')
    if type(value) not in (int, float) or not math.isfinite(value):
        raise ValueError('native gesture value must be finite')
    pair(record.get('delta'), 'native gesture delta')
    return key


def rectangle(value, name):
    if not isinstance(value, list) or len(value) != 4 or any(
            type(v) not in (int, float) or not math.isfinite(v) for v in value):
        raise ValueError(f'{name} requires four finite coordinates')
    if value[2] <= 0 or value[3] <= 0 or not math.isfinite(value[0]+value[2]) or not math.isfinite(value[1]+value[3]):
        raise ValueError(f'{name} requires positive finite bounds')
    return value


def contains(outer, inner):
    tolerance = 1e-6
    return outer[0] <= inner[0]+tolerance and outer[1] <= inner[1]+tolerance and (
        inner[0]+inner[2] <= outer[0]+outer[2]+tolerance and
        inner[1]+inner[3] <= outer[1]+outer[3]+tolerance)


def check_work(record):
    work = record.get('work')
    if work is None:
        return
    if not isinstance(work, dict):
        raise ValueError('work counters must be an object or explicitly unavailable')
    sampled = finite(work.get('sample_time'), 'work.sample_time')
    if sampled > record['time']:
        raise ValueError('work sample is newer than its content stamp')
    maximum_running = integer(work.get('maximum_running'), 'maximum_running', 1, 2**20)
    maximum_queued = integer(work.get('maximum_queued'), 'maximum_queued', 1, 2**20)
    running = integer(work.get('raster_running'), 'raster_running', 0, maximum_running)
    queued = integer(work.get('raster_queued'), 'raster_queued', 0, maximum_queued)
    integer(work.get('interactive_running'), 'interactive_running', 0, running)
    integer(work.get('interactive_queued'), 'interactive_queued', 0, queued)
    completed = integer(work.get('raster_completed'), 'raster_completed')
    integer(work.get('raster_cancelled'), 'raster_cancelled', 0, completed)
    last = work.get('last_worker')
    if last is not None:
        if not isinstance(last, dict):
            raise ValueError('last worker must be a timing object or unavailable')
        if integer(last.get('completion_ordinal'), 'worker completion ordinal', 1) != completed:
            raise ValueError('last worker ordinal differs from the global completion snapshot')
        queued_at = finite(last.get('queued_time'), 'worker queued time')
        started_at = finite(last.get('started_time'), 'worker started time')
        finished_at = finite(last.get('finished_time'), 'worker finished time')
        if not queued_at <= started_at <= finished_at <= sampled:
            raise ValueError('worker timestamps must be ordered before their GUI sample')
        if any(type(last.get(name)) is not bool for name in ('interactive', 'cancelled')):
            raise ValueError('worker class and cancellation must be explicit booleans')
        if last['cancelled'] and work['raster_cancelled'] == 0:
            raise ValueError('a cancelled last worker requires a cancelled completion')
    for name in ('reader_pending_rasters', 'reader_pending_commands'):
        if name not in work:
            raise ValueError('reader work availability must be explicit')
        if work[name] is not None:
            integer(work[name], name, 0, 2**31-1)
    if (work['reader_pending_rasters'] is None) != (work['reader_pending_commands'] is None):
        raise ValueError('reader work availability must match its owner')


def check_content(record):
    key = content_key(record)
    finite(record.get('time'), 'content.time')
    check_zoom(record.get('zoom'), 'content.zoom')
    integer(record.get('epoch'), 'epoch', 1)
    surface = record.get('surface')
    if not isinstance(surface, dict):
        raise ValueError('content requires its actual surface metadata')
    integer(surface.get('width'), 'surface.width', 1, 2**31-1)
    integer(surface.get('height'), 'surface.height', 1, 2**31-1)
    if finite(surface.get('dpr'), 'surface.dpr') <= 0:
        raise ValueError('surface DPR must be positive')
    integer(surface.get('graphics_api'), 'surface.graphics_api', 0, 32)
    if type(surface.get('exposed')) is not bool:
        raise ValueError('surface exposure must be explicit')
    if 'keyboard_active' in surface and type(surface['keyboard_active']) is not bool:
        raise ValueError('surface keyboard focus must be a boolean when recorded')
    if 'scene_sync_on_gui_thread' in surface and type(surface['scene_sync_on_gui_thread']) is not bool:
        raise ValueError('scene sync thread observation must be a boolean')
    check_work(record)
    page_count = integer(record.get('page_count'), 'page_count', 0, 2**32-1)
    pages, sources = record.get('pages'), record.get('sources')
    if not isinstance(pages, list) or len(pages) > 512 or not isinstance(sources, list) or len(pages) != len(sources):
        raise ValueError('content pages and sources must have equal, bounded lengths')
    for page in pages:
        integer(page, 'page', 0, page_count-1)
    if pages != sorted(set(pages)) or any(not isinstance(source, str) or source not in SOURCES for source in sources):
        raise ValueError('content pages must be unique/sorted and source roles must be known')
    for name in ('geometry_unsupported', 'truncated', 'duplicate_page_items', 'context_mismatch', 'sharp'):
        if type(record.get(name)) is not bool:
            raise ValueError(f'{name} must explicitly be true or false')
    count = integer(record.get('page_quads'), 'page_quads', 0, 4096)
    integer(record.get('paper_quads'), 'paper_quads', 0, 512)
    integer(record.get('tile_quads'), 'tile_quads', 0, count)
    anchor = integer(record.get('anchor_page'), 'anchor_page', -1, max(-1, page_count-1))
    integer(record.get('anchor_page_quads'), 'anchor_page_quads', 0, count)
    expected_source = dict(zip(pages, sources)).get(anchor, 'none') if anchor >= 0 else 'unavailable'
    if record.get('anchor_source') != expected_source:
        raise ValueError('anchor_source does not match this content commit')
    details = record.get('page_sources')
    if not isinstance(details, list) or len(details) > 512:
        raise ValueError('page_sources must be a bounded array')
    drawn, actual_count, actual_tiles, actual_anchor = set(), 0, 0, 0
    for detail in details:
        if not isinstance(detail, dict):
            raise ValueError('page_sources entries must be objects')
        page = integer(detail.get('page'), 'page_sources.page', 0, page_count-1)
        paper = rectangle(detail['paper_rect'], 'paper_rect') if 'paper_rect' in detail else None
        if 'item_rect' in detail:
            item = rectangle(detail['item_rect'], 'item_rect')
            if paper is None or not contains(item, paper):
                raise ValueError('unclipped item bounds must contain the visible paper')
        quads = detail.get('quads')
        if not isinstance(quads, list) or len(quads) > 4096-actual_count:
            raise ValueError('quads must be a bounded array')
        for quad in quads:
            if not isinstance(quad, dict):
                raise ValueError('quad entries must be objects')
            rect, role = quad.get('rect'), quad.get('source')
            if not isinstance(rect, list) or len(rect) != 4 or any(type(v) not in (int, float) or not math.isfinite(v) for v in rect) or rect[2] <= 0 or rect[3] <= 0:
                raise ValueError('a visible quad must have four finite coordinates and positive extent')
            if not isinstance(role, str) or role not in SOURCES or role == 'none':
                raise ValueError('a visible quad has an unknown source role')
            actual_count += 1
            actual_tiles += int('tile' in role)
            actual_anchor += int(page == anchor)
            drawn.add(page)
    if actual_count != count or actual_tiles != record['tile_quads'] or actual_anchor != record['anchor_page_quads']:
        raise ValueError('content quad counts disagree with the committed geometry')
    if record.get('content_pages') != sorted(drawn):
        raise ValueError('content_pages disagree with the nonempty geometry')
    if record['paper_quads'] != len(details):
        raise ValueError('paper_quads disagree with the visible page items')
    if record['sharp'] and (not count or not pages or any(record[name] for name in ('context_mismatch', 'geometry_unsupported', 'truncated', 'duplicate_page_items'))):
        raise ValueError('empty, ambiguous or unsupported content cannot be sharp')
    return key


PANE_STAMP = ('epoch', 'anchor_page', 'anchor_source', 'page_quads', 'anchor_page_quads',
              'paper_quads', 'tile_quads', 'content_pages', 'offset_pt', 'zoom', 'mode',
              'geometry_unsupported', 'truncated', 'work', 'pane_rect', 'context_mismatch', 'sharp')


def split_panes(content):
    if not any(key in content for key in ('active_pane', 'secondary_pane', 'pane_rect')):
        return [content]
    peer = content.get('secondary_pane')
    if not isinstance(peer, dict) or content.get('active_pane') not in ('primary', 'secondary'):
        raise ValueError('document split requires both pane contexts and the active pane')
    shared = ('time', 'instance', 'content_seq', 'surface')
    if any(field in peer for field in (*shared, 'secondary_pane', 'active_pane')):
        raise ValueError('secondary pane cannot override shared frame metadata')
    check_content({**peer, **{name: content[name] for name in shared}})
    bounds = []
    for pane in (content, peer):
        if 'pane_rect' not in pane and pane['context_mismatch']:
            continue  # A missing context is reported as incomplete by the caller.
        area = rectangle(pane.get('pane_rect'), 'pane_rect')
        bounds.append(area)
        for detail in pane['page_sources']:
            paper = rectangle(detail.get('paper_rect'), 'paper_rect')
            if not contains(area, paper) or any(not contains(paper, q['rect']) for q in detail['quads']):
                raise ValueError('clipped scene geometry escaped its pane')
    if len(bounds) == 2:
        left, right = sorted(bounds)
        if left[0] + left[2] > right[0] + 1e-6:
            raise ValueError('overlapping document panes')
    return [content, peer]


def epoch_summary(queued, contents, instance, secondary=False):
    epochs = []
    for epoch in sorted({r['epoch'] for r in queued}):
        group = [r for r in queued if r['epoch'] == epoch]
        first = next((r for r in group if r['page_quads'] > 0), None)
        paper = next((r for r in group if r['paper_quads'] > 0 and r['page_quads'] == 0), None)
        commit = contents[(instance, first['content_seq'])] if first else None
        if commit and secondary:
            commit = commit['secondary_pane']
        epochs.append({'epoch': epoch, 'first_content_seq': first['content_seq'] if first else None,
                       'first_scene_queue_time': first['time'] if first else None,
                       'anchor_source': commit['anchor_source'] if commit else 'unavailable',
                       'source_labels': [_common.source_label(page, role, commit['anchor_page']) for page, role in zip(commit['pages'], commit['sources'])] if commit else [],
                       'scene_paper_only_to_content_ms': (first['time']-paper['time'])*1000 if first and paper and paper['time'] <= first['time'] else None})
    return epochs


def summarize(records):
    if not records or any(not isinstance(record, dict) for record in records):
        raise ValueError('a Qt trace must contain object records')
    starts = [r for r in records if r.get('kind') == 'trace-start']
    ends = [r for r in records if r.get('kind') == 'trace-end']
    if len(starts) != 1 or type(starts[0].get('schema_version')) is not int or starts[0].get('schema_version') != 1 or starts[0].get('backend') != 'qt-scene':
        raise ValueError('expected one schema-1 Qt trace-start record')
    issues = []
    if len(ends) != 1 or records[-1].get('kind') != 'trace-end':
        issues.append('missing or misplaced trace-end')
    if records[0].get('kind') != 'trace-start':
        issues.append('misplaced trace-start')
    if any(r.get('kind') in ('trace-gap', 'trace-error') or r.get('dropped_records', 0) for r in records):
        issues.append('diagnostic records were lost or recording failed')
    contents, input_keys, wheels, gestures = {}, set(), {}, {}
    for record in records:
        finite(record.get('time'), 'record.time')
        if 'dropped_records' in record:
            integer(record['dropped_records'], 'dropped_records')
        kind = record.get('kind')
        if kind in ('input-wheel', 'input-native-gesture'):
            key = check_wheel(record) if kind == 'input-wheel' else check_native_gesture(record)
            if key in input_keys:
                raise ValueError('duplicate input sequence')
            input_keys.add(key)
            # Arrivals are diagnostic evidence, not handling or presentation.
            fields = ('kind', 'time', 'instance', 'input_seq', 'position',
                      'modifiers', 'device_type', 'zoom_before')
            fields += (('pixel_delta', 'angle_delta', 'phase', 'source') if kind == 'input-wheel'
                       else ('gesture_type', 'finger_count', 'value', 'delta'))
            event = {name: record.get(name) for name in fields}
            if 'keyboard_active_before' in record:
                event['keyboard_active_before'] = record['keyboard_active_before']
            if 'pane_under_pointer' in record:
                event['pane_under_pointer'] = record['pane_under_pointer']
            (wheels if kind == 'input-wheel' else gestures).setdefault(key[0], []).append(event)
        if record.get('kind') == 'content':
            key = check_content(record)
            if key in contents:
                raise ValueError('duplicate (instance, content_seq)')
            contents[key] = record
            for pane in split_panes(record):
                if any(pane[name] for name in ('context_mismatch', 'geometry_unsupported', 'truncated', 'duplicate_page_items')):
                    issues.append('some content commits have unavailable context or geometry')
                if 'unattributed' in pane['sources']:
                    issues.append('some scene assets have no recorded admission provenance')
    frames, frame_keys, associations = [], set(), {}
    for record in records:
        if record.get('kind') != 'frame':
            continue
        if record.get('presented') is not False or record.get('presented_time') not in (None, 'unavailable'):
            raise ValueError('a Qt scene trace must not claim a presentation timestamp')
        stage = record.get('stage')
        if stage not in STAGES:
            raise ValueError('unknown Qt frame stage')
        if record.get('unattributed') is True:
            issues.append('some terminal frames have no synchronized content stamp')
            continue
        key = content_key(record)
        content = contents.get(key)
        if content is None or record['time'] < content['time']:
            raise ValueError('frame refers to missing or future content')
        sequence = integer(record.get('frame_seq'), 'frame_seq', 1)
        identity = (key[0], sequence)
        terminal = (*identity, stage)
        if terminal in frame_keys:
            raise ValueError('duplicate terminal stage for one scene frame')
        frame_keys.add(terminal)
        if identity in associations and associations[identity] != key:
            raise ValueError('one scene frame refers to different content commits')
        associations[identity] = key
        if 'secondary_pane' in content:
            peer = content['secondary_pane']
            if record.get('secondary_pane') != {k: peer[k] for k in PANE_STAMP if k in peer}:
                raise ValueError('secondary pane differs from its frozen content stamp')
        elif 'secondary_pane' in record:
            raise ValueError('unexpected secondary pane')
        # Older single-pane terminals omitted sharp and context_mismatch.
        required = PANE_STAMP if 'secondary_pane' in content else PANE_STAMP[:-2]
        for name in (*required, 'surface', 'active_pane'):
            if record.get(name) != content.get(name):
                raise ValueError(f'frame {name} differs from its frozen content stamp')
        frames.append(record)
    if not contents or not frames:
        issues.append('no attributed scene frames')
    stages = {}
    for instance, sequence, stage in frame_keys:
        stages.setdefault((instance, sequence), set()).add(stage)
    if any(observed != STAGES for observed in stages.values()):
        issues.append('some scene frames are missing a queue or submission callback')
    instances = {}
    for instance in sorted({key[0] for key in contents} | set(wheels) | set(gestures)):
        selected = sorted((r for r in frames if r['instance'] == instance), key=lambda r: r['time'])
        queued = [r for r in selected if r['stage'] == 'scene-queued']
        submitted = [r for r in selected if r['stage'] == 'scene-submitted']
        intervals = [(right['time']-left['time'])*1000 for left, right in zip(queued, queued[1:])]
        epochs = epoch_summary(queued, contents, instance)
        surfaces = {json.dumps(r['surface'], sort_keys=True): r['surface']
                    for key, r in contents.items() if key[0] == instance}
        work = [r['work'] for key, r in contents.items() if key[0] == instance and isinstance(r.get('work'), dict)]
        reader_work = [r for r in work if r.get('reader_pending_rasters') is not None]
        observed_workers = {}
        for sampled in work:
            last = sampled.get('last_worker')
            if not isinstance(last, dict):
                continue
            ordinal = last['completion_ordinal']
            if ordinal in observed_workers and observed_workers[ordinal]['worker'] != last:
                raise ValueError('one worker completion changed its frozen timing')
            if ordinal not in observed_workers or sampled['sample_time'] < observed_workers[ordinal]['sample_time']:
                observed_workers[ordinal] = {'worker': last, 'sample_time': sampled['sample_time']}
        timings = list(observed_workers.values())
        worker_summary = {
            'distinct_observed_completions': len(timings),
            'queue_wait_ms': _common.stats([(r['worker']['started_time']-r['worker']['queued_time'])*1000 for r in timings]),
            'worker_lifetime_ms': _common.stats([(r['worker']['finished_time']-r['worker']['started_time'])*1000 for r in timings]),
            'finish_to_first_gui_sample_ms': _common.stats([(r['sample_time']-r['worker']['finished_time'])*1000 for r in timings]),
            'scope': 'Sparse last-completed-task observations, deduplicated by ordinal; omitted jobs and CPU/GPU execution remain unknown.'}
        work_summary = {
            'sampled_content_count': len(work), 'known_reader_count': len(reader_work), 'worker_timings': worker_summary,
            'observed_max_raster_running': max((r['raster_running'] for r in work), default=None),
            'observed_max_raster_queued': max((r['raster_queued'] for r in work), default=None),
            'observed_max_reader_pending_rasters': max((r['reader_pending_rasters'] for r in reader_work), default=None),
            'reader_raster_drained_sample_count': sum(r['reader_pending_rasters'] == 0 for r in reader_work) if reader_work else None,
            'scope': 'GUI-captured task lifetimes/requests; workers include lock waits and cancelled work, not PDFium parallel CPU execution or all-process idle.'}
        instances[instance] = {'scene_queued': len(queued), 'scene_submitted': len(submitted),
                               'surfaces': list(surfaces.values()),
                               'wheel_arrivals': sorted(wheels.get(instance, []), key=lambda r: r['time']),
                               'native_gesture_arrivals': sorted(gestures.get(instance, []), key=lambda r: r['time']),
                               'work_observations': work_summary,
                               'queue_interval_ms': _common.stats(intervals), 'epochs': epochs}
        if any(key[0] == instance and 'secondary_pane' in c for key, c in contents.items()):
            # Do not duplicate scene timestamps or worker completions as extra frames.
            peers = [dict(r['secondary_pane'], time=r['time'], content_seq=r['content_seq'])
                     for r in queued if 'secondary_pane' in r]
            instances[instance]['secondary_epochs'] = epoch_summary(peers, contents, instance, secondary=True)
            instances[instance]['split_queues'] = len(peers)
            instances[instance]['both_panes_sharp_queues'] = sum(
                r['sharp'] and r['secondary_pane']['sharp'] for r in queued if 'secondary_pane' in r)
    return {'schema_version': 1, 'complete': not issues, 'issues': sorted(set(issues)),
            'capture_boundaries': [{name: r.get(name) for name in ('time', 'instance', 'stage', 'reason')}
                                   for r in records if r.get('kind') == 'trace-boundary'],
            'dropped_records': max((r.get('dropped_records', 0) for r in records), default=0),
            'basis': 'Qt scene geometry and queue/submit callbacks, before renderer/compositor occlusion',
            'physical_presentation_available': False, 'presented_fps': None, 'gpu_time_ms': None,
            'presentation_reason': 'No compositor presentation timestamps were collected.',
            'instances': instances}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--output', type=Path, help='write a new report file; existing files are protected')
    args = parser.parse_args()
    try:
        result = summarize(load(args.log))
        encoded = json.dumps(result, indent=2, allow_nan=False) + '\n'
        if args.output:
            with args.output.open('x', encoding='utf-8') as output:
                output.write(encoded)
        else:
            sys.stdout.write(encoded)
        return 0 if result['complete'] else 1
    except (OSError, UnicodeError, ValueError, TypeError, KeyError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    sys.exit(main())
