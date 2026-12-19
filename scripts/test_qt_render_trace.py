"""Checks exact scene/content association and refusal of misleading Qt measurements."""
import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('qt_render_trace', Path(__file__).with_name('analyze-qt-render-trace.py'))
trace = importlib.util.module_from_spec(spec)
spec.loader.exec_module(trace)


def content(instance='one', sequence=1, time=1, source='page-raster'):
    draws = [] if source == 'none' else [{'rect': [10, 20, 100, 200], 'source': source}]
    count = len(draws)
    return {'kind': 'content', 'time': time, 'instance': instance, 'content_seq': sequence,
            'epoch': 1, 'page_count': 1, 'anchor_page': 0, 'anchor_source': source,
            'context_mismatch': False, 'geometry_unsupported': False, 'truncated': False,
            'duplicate_page_items': False, 'sharp': source in ('page-raster', 'tile'),
            'offset_pt': 0, 'mode': 'pdf-canvas', 'pages': [0], 'sources': [source],
            'content_pages': [0] if count else [], 'page_quads': count,
            'paper_quads': 1, 'tile_quads': count if 'tile' in source else 0,
            'anchor_page_quads': count, 'surface': {'width': 1200, 'height': 820,
            'dpr': 1, 'graphics_api': 1, 'exposed': True},
            'page_sources': [{'page': 0, 'source': source, 'quads': draws}]}


def frame(commit, sequence=1, time=1.1, stage='scene-queued'):
    fields = ('instance', 'content_seq', 'epoch', 'anchor_page', 'anchor_source',
              'page_quads', 'anchor_page_quads', 'paper_quads', 'tile_quads',
              'content_pages', 'surface', 'offset_pt', 'mode',
              'geometry_unsupported', 'truncated')
    result = {key: copy.deepcopy(commit[key]) for key in fields}
    result.update(kind='frame', frame_seq=sequence, time=time, stage=stage,
                  presented=False, presented_time='unavailable')
    if 'work' in commit:
        result['work'] = copy.deepcopy(commit['work'])
    return result


def capture(*records, pair_stages=True):
    # A complete fixture has both independent callbacks for each scene frame.
    # Deliberately truncated fixtures opt out below.
    records = list(records)
    if pair_stages:
        identities = {(r['instance'], r['frame_seq'], r['stage'])
                      for r in records if r.get('kind') == 'frame'}
        for record in list(records):
            if record.get('kind') != 'frame':
                continue
            other = 'scene-submitted' if record['stage'] == 'scene-queued' else 'scene-queued'
            if (record['instance'], record['frame_seq'], other) not in identities:
                counterpart = copy.deepcopy(record)
                counterpart['stage'] = other
                records.append(counterpart)
    return [{'kind': 'trace-start', 'time': 0, 'schema_version': 1, 'backend': 'qt-scene'},
            *records, {'kind': 'trace-end', 'time': 100, 'dropped_records': 0}]


def split_capture():
    commit = content()
    peer = content(source='tile')
    for field in ('instance', 'time', 'surface', 'kind', 'content_seq'):
        del peer[field]
    peer.update(epoch=4, pane_rect=[600, 0, 600, 820], zoom=1.75)
    commit.update(pane_rect=[0, 0, 599, 820], active_pane='secondary', secondary_pane=peer)
    for pane, x in ((commit, 10), (peer, 610)):
        detail = pane['page_sources'][0]
        detail['paper_rect'] = [x, 20, 100, 200]
        detail['quads'][0]['rect'][0] = x
    terminal = frame(commit)
    for name in ('active_pane', 'sharp', 'context_mismatch', 'pane_rect'):
        terminal[name] = copy.deepcopy(commit[name])
    terminal['secondary_pane'] = {k: copy.deepcopy(peer[k]) for k in trace.PANE_STAMP if k in peer}
    return capture(commit, terminal)


class QtTraceTests(unittest.TestCase):
    def test_split_keeps_independent_epochs_on_one_surface(self):
        result = trace.summarize(split_capture())
        self.assertTrue(result['complete'])
        surface = result['instances']['one']
        self.assertEqual(surface['scene_queued'], 1)
        self.assertEqual(surface['split_queues'], 1)
        self.assertEqual(surface['both_panes_sharp_queues'], 1)
        self.assertEqual(surface['epochs'][0]['anchor_source'], 'page-raster')
        self.assertEqual(surface['secondary_epochs'][0]['anchor_source'], 'tile')
        self.assertEqual(surface['secondary_epochs'][0]['epoch'], 4)

    def test_split_pointer_location_does_not_imply_activation(self):
        records = split_capture()
        wheel = {'kind': 'input-wheel', 'time': 1.2, 'instance': 'one', 'input_seq': 1,
                 'position': [110, 120], 'pixel_delta': [0, 0], 'angle_delta': [0, -120],
                 'modifiers': 0, 'phase': 0, 'device_type': 4, 'source': 0,
                 'pane_under_pointer': 'primary', 'zoom_before': 1.5}
        records.insert(-1, wheel)
        result = trace.summarize(records)
        self.assertEqual(result['instances']['one']['wheel_arrivals'], [wheel])
        for pane in ('left', 'unattributed'):
            wheel['pane_under_pointer'] = pane
            with self.assertRaises(ValueError):
                trace.summarize(records)
        wheel['zoom_before'] = None
        self.assertTrue(trace.summarize(records)['complete'])

    def test_split_terminal_cannot_drop_or_reassign_a_pane(self):
        for field in ('secondary_pane', 'active_pane', 'pane_rect'):
            records = split_capture()
            del records[2][field]
            with self.assertRaises(ValueError):
                trace.summarize(records)
        for field in ('zoom', 'anchor_page', 'epoch', 'page_quads'):
            records = split_capture()
            records[3]['secondary_pane'][field] = 99
            with self.assertRaises(ValueError):
                trace.summarize(records)

    def test_split_refuses_wrong_surface_or_geometry(self):
        for mutation in ({'surface': {}}, {'instance': 'two'}, {'secondary_pane': {}},
                         {'pane_rect': [10, 0, 1000, 820]}, {'page_count': 0}):
            records = split_capture()
            records[1]['secondary_pane'].update(mutation)
            with self.assertRaises(ValueError):
                trace.summarize(records)
        records = split_capture()
        records[1]['secondary_pane']['page_sources'][0]['quads'][0]['rect'][0] = 10
        with self.assertRaisesRegex(ValueError, 'escaped'):
            trace.summarize(records)

    def test_secondary_mismatch_marks_the_whole_trace_incomplete(self):
        records = split_capture()
        for record in records[1:4]:
            record['secondary_pane'].update(sharp=False, context_mismatch=True)
        result = trace.summarize(records)
        self.assertFalse(result['complete'])
        self.assertEqual(result['instances']['one']['both_panes_sharp_queues'], 0)


    def test_worker_timing_separates_queue_work_and_first_gui_sample(self):
        first=content();first['work']={'sample_time':.9,'raster_running':0,'raster_queued':0,
            'interactive_running':0,'interactive_queued':0,'raster_completed':10,'raster_cancelled':0,
            'maximum_running':2,'maximum_queued':32,'reader_pending_rasters':0,'reader_pending_commands':0,
            'last_worker':{'completion_ordinal':10,'queued_time':.2,'started_time':.4,'finished_time':.5,
                           'interactive':True,'cancelled':False}}
        first['surface']['scene_sync_on_gui_thread']=True
        bad_thread=copy.deepcopy(first);bad_thread['surface']['scene_sync_on_gui_thread']=1
        with self.assertRaisesRegex(ValueError,'sync thread'):
            trace.summarize(capture(bad_thread,frame(bad_thread)))
        later=copy.deepcopy(first);later.update(content_seq=2,time=2);later['work']['sample_time']=1.9
        result=trace.summarize(capture(later,frame(later,2,2.1),first,frame(first)))
        timings=result['instances']['one']['work_observations']['worker_timings']
        self.assertEqual(timings['distinct_observed_completions'],1)
        self.assertAlmostEqual(timings['queue_wait_ms']['max'],200)
        self.assertAlmostEqual(timings['worker_lifetime_ms']['max'],100)
        self.assertAlmostEqual(timings['finish_to_first_gui_sample_ms']['max'],400)
        for patch in [{'completion_ordinal':9},{'queued_time':.6},{'started_time':.6},
                      {'finished_time':1.},{'interactive':1},{'cancelled':True}]:
            bad=copy.deepcopy(first);bad['work']['last_worker'].update(patch)
            with self.subTest(patch=patch),self.assertRaises(ValueError):trace.summarize(capture(bad,frame(bad)))
        later['work']['last_worker']['started_time']=.3
        with self.assertRaisesRegex(ValueError,'completion changed'):
            trace.summarize(capture(first,frame(first),later,frame(later,2,2.1)))
        first['work']['last_worker']=None
        self.assertTrue(trace.summarize(capture(first,frame(first)))['complete'])

    def test_work_counts_are_typed_optional_and_frozen(self):
        commit = content()
        legacy = trace.summarize(capture(commit,frame(commit)))['instances']['one']['work_observations']
        self.assertIsNone(legacy['observed_max_raster_running'])
        work = {'sample_time':.9,'raster_running':1,'raster_queued':2,
                'interactive_running':1,'interactive_queued':1,'raster_completed':10,
                'raster_cancelled':3,'maximum_running':2,'maximum_queued':32,
                'reader_pending_rasters':2,'reader_pending_commands':0}
        commit['work'] = work
        result = trace.summarize(capture(commit,frame(commit)))
        observed = result['instances']['one']['work_observations']
        self.assertEqual(observed['observed_max_raster_running'],1)
        self.assertEqual(observed['observed_max_reader_pending_rasters'],2)
        self.assertEqual(observed['reader_raster_drained_sample_count'],0)
        for patch in [{'raster_running':3},{'raster_queued':33},{'raster_queued':True},
                      {'interactive_running':2},{'interactive_queued':3},
                      {'raster_cancelled':11},{'reader_pending_rasters':-1},
                      {'sample_time':1.1},{'maximum_running':0},{'reader_pending_commands':None}]:
            bad=copy.deepcopy(commit);bad['work'].update(patch)
            with self.subTest(patch=patch),self.assertRaises(ValueError):
                trace.summarize(capture(bad,frame(bad)))
        bad=copy.deepcopy(commit);del bad['work']['reader_pending_rasters']
        with self.assertRaisesRegex(ValueError,'explicit'):
            trace.summarize(capture(bad,frame(bad)))
        wrong=frame(commit);wrong['work']['raster_queued']=0
        with self.assertRaisesRegex(ValueError,'frozen'):
            trace.summarize(capture(commit,wrong))
        commit['work']=work | {'reader_pending_rasters':None,'reader_pending_commands':None}
        observed=trace.summarize(capture(commit,frame(commit)))['instances']['one']['work_observations']
        self.assertIsNone(observed['observed_max_reader_pending_rasters'])
        self.assertIsNone(observed['reader_raster_drained_sample_count'])
        commit['work']=None
        self.assertTrue(trace.summarize(capture(commit,frame(commit)))['complete'])

    def test_keyboard_focus_is_optional_for_legacy_but_typed_when_recorded(self):
        commit = content()
        wheel = {'kind': 'input-wheel', 'time': .8, 'instance': 'one',
                 'input_seq': 1, 'position': [120.25,300.5], 'pixel_delta': [0,0],
                 'angle_delta': [0,-120], 'modifiers': 0, 'phase': 0,
                 'device_type': 4, 'source': 0, 'zoom_before': 1.49,
                 'keyboard_active_before': True}
        result = trace.summarize(capture(wheel,commit,frame(commit)))
        self.assertIs(result['instances']['one']['wheel_arrivals'][0].get('keyboard_active_before'),True)
        for wrong in [0,1,None,'true']:
            bad = copy.deepcopy(commit)
            bad['surface']['keyboard_active'] = wrong
            with self.subTest(surface=wrong), self.assertRaises(ValueError):
                trace.summarize(capture(bad,frame(bad)))
            with self.subTest(input=wrong), self.assertRaises(ValueError):
                trace.summarize(capture(wheel | {'keyboard_active_before': wrong},commit,frame(commit)))

    def test_native_gestures_are_whitelisted_arrivals_and_share_input_identity(self):
        commit = content()
        gesture = {'kind':'input-native-gesture','time':.8,'instance':'one','input_seq':1,
                   'position':[120.25,300.5],'delta':[0.,0.], 'value':-.2,
                   'gesture_type':3,'finger_count':2,'modifiers':0,'device_type':4,
                   'zoom_before':1.49,'keyboard_active_before':True}
        result = trace.summarize(capture(gesture | {'question':'UNTRUSTED_BODY'},commit,frame(commit)))
        self.assertEqual(result['instances']['one']['native_gesture_arrivals'],[gesture])
        self.assertIsNone(result['presented_fps'])
        for patch in [{'value':float('nan')},{'finger_count':-1},{'delta':[0,float('inf')]}]:
            with self.subTest(patch=patch),self.assertRaises(ValueError):
                trace.summarize(capture(gesture | patch,commit,frame(commit)))
        wheel = {'kind':'input-wheel','time':.9,'instance':'one','input_seq':1,
                 'position':[0,0],'pixel_delta':[0,0],'angle_delta':[0,-120],
                 'modifiers':0,'phase':0,'device_type':1,'source':0,'zoom_before':1.49}
        with self.assertRaisesRegex(ValueError,'duplicate'):
            trace.summarize(capture(gesture,wheel,commit,frame(commit)))

    def test_unclipped_item_bounds_contain_visible_geometry(self):
        commit = content()
        detail = commit['page_sources'][0]
        detail['item_rect'] = [-10.,-20.,400.,500.]
        detail['paper_rect'] = [10.,20.,100.,200.]
        self.assertTrue(trace.summarize(capture(commit,frame(commit)))['complete'])
        for patch in [{'item_rect':[0,0,1,1]}, {'item_rect':[0,0,0,100]},
                      {'item_rect':[float('nan'),0,100,100]}, {'paper_rect':[0,0,-1,2]}]:
            bad = copy.deepcopy(commit)
            bad['page_sources'][0].update(patch)
            with self.subTest(patch=patch),self.assertRaises(ValueError):
                trace.summarize(capture(bad,frame(bad)))

    def test_wheel_arrivals_remain_input_evidence_without_claiming_handling(self):
        commit = content()
        wheel = {'kind': 'input-wheel', 'time': .8, 'instance': 'one',
                 'input_seq': 1, 'position': [120.25, 300.5],
                 'pixel_delta': [0, 0], 'angle_delta': [0, -120],
                 'modifiers': 0, 'phase': 0, 'device_type': 1,
                 'source': 0, 'zoom_before': 1.49}
        result = trace.summarize(capture(wheel, commit, frame(commit)))
        self.assertTrue(result['complete'])
        self.assertEqual(result['instances']['one']['wheel_arrivals'], [wheel])
        self.assertNotIn('handled', result['instances']['one']['wheel_arrivals'][0])
        self.assertIsNone(result['presented_fps'])

    def test_invalid_or_duplicate_wheel_arrivals_are_rejected(self):
        commit = content()
        wheel = {'kind': 'input-wheel', 'time': .8, 'instance': 'one',
                 'input_seq': 1, 'position': [120.25, 300.5],
                 'pixel_delta': [0, 0], 'angle_delta': [0, -120],
                 'modifiers': 0, 'phase': 0, 'device_type': 1,
                 'source': 0, 'zoom_before': 1.49}
        for patch in [{'position': [float('nan'), 0]}, {'angle_delta': [0, 1.5]},
                      {'input_seq': 0}, {'modifiers': -1}, {'zoom_before': 0}]:
            bad = wheel | patch
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                trace.summarize(capture(bad, commit, frame(commit)))
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            trace.summarize(capture(wheel, wheel, commit, frame(commit)))

    def test_zoom_is_frozen_with_a_scene_and_old_traces_remain_readable(self):
        legacy = content()
        self.assertTrue(trace.summarize(capture(legacy, frame(legacy)))['complete'])
        commit = content() | {'zoom': 1.49}
        event = frame(commit) | {'zoom': 1.49}
        self.assertTrue(trace.summarize(capture(commit, event))['complete'])
        event['zoom'] = 2
        with self.assertRaisesRegex(ValueError, 'zoom'):
            trace.summarize(capture(commit, event))

    def test_mid_frame_attachment_boundary_is_visible_and_has_no_fabricated_frame(self):
        commit = content()
        boundary = {'kind': 'trace-boundary', 'time': .5, 'instance': 'one',
                    'stage': 'scene-queued', 'reason': 'observer-attached-after-frame-start'}
        result = trace.summarize(capture(boundary, commit, frame(commit)))
        self.assertTrue(result['complete'])
        self.assertEqual(result['capture_boundaries'], [{key: boundary[key] for key in ('time', 'instance', 'stage', 'reason')}])
        self.assertEqual(result['instances']['one']['scene_queued'], 1)
        self.assertIsNone(result['presented_fps'])

    def test_missing_callbacks_and_misplaced_header_make_measurement_incomplete(self):
        commit = content()
        for stage in ('scene-queued', 'scene-submitted'):
            result = trace.summarize(capture(commit, frame(commit, stage=stage), pair_stages=False))
            self.assertFalse(result['complete'])
            self.assertTrue(any('missing a queue or submission' in issue for issue in result['issues']))
        records = capture(commit, frame(commit))
        records[0], records[1] = records[1], records[0]
        self.assertFalse(trace.summarize(records)['complete'])

    def test_paper_only_interval_uses_scene_queue_time_and_never_presentation(self):
        paper, pixels = content(source='none'), content(sequence=2, time=2, source='history')
        result = trace.summarize(capture(paper, frame(paper), pixels, frame(pixels, sequence=2, time=2.1)))
        self.assertTrue(result['complete'])
        self.assertIsNone(result['presented_fps'])
        self.assertIsNone(result['gpu_time_ms'])
        self.assertFalse(result['physical_presentation_available'])
        epoch = result['instances']['one']['epochs'][0]
        self.assertEqual(epoch['anchor_source'], 'history')
        self.assertAlmostEqual(epoch['scene_paper_only_to_content_ms'], 1000)
        self.assertEqual(epoch['source_labels'], ['low-res history fallback'])

    def test_later_content_cannot_relabel_a_frozen_earlier_frame(self):
        old, new = content(source='history'), content(sequence=2, time=1.01)
        result = trace.summarize(capture(old, new, frame(old, time=1.02), frame(new, sequence=2, time=1.03)))
        self.assertTrue(result['complete'])
        self.assertEqual(result['instances']['one']['epochs'][0]['anchor_source'], 'history')

    def test_content_sequence_numbers_are_scoped_to_the_window_instance(self):
        first, second = content(source='history'), content(instance='two', source='tile')
        result = trace.summarize(capture(first, second, frame(first), frame(second)))
        self.assertEqual(result['instances']['one']['epochs'][0]['anchor_source'], 'history')
        self.assertEqual(result['instances']['two']['epochs'][0]['anchor_source'], 'tile')

    def test_queued_and_submitted_stages_must_keep_the_same_content(self):
        first, second = content(), content(sequence=2, time=1.01)
        with self.assertRaisesRegex(ValueError, 'different content'):
            trace.summarize(capture(first, second, frame(first), frame(second, stage='scene-submitted', time=1.2)))

    def test_missing_or_future_content_and_mutated_epoch_are_rejected(self):
        commit = content()
        for key, value in [('content_seq', 77), ('time', .1), ('epoch', 2), ('page_quads', 2)]:
            event = frame(commit)
            event[key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                trace.summarize(capture(commit, event))

    def test_duplicate_commits_and_terminal_callbacks_are_rejected(self):
        commit = content()
        for records in [(commit, commit, frame(commit)), (commit, frame(commit), frame(commit))]:
            with self.assertRaisesRegex(ValueError, 'duplicate'):
                trace.summarize(capture(*records))

    def test_fake_presentation_is_rejected_even_with_a_valid_scene_frame(self):
        commit = content()
        for patch in [{'presented': True}, {'presented_time': 1.1}]:
            event = frame(commit)
            event.update(patch)
            with self.assertRaisesRegex(ValueError, 'presentation'):
                trace.summarize(capture(commit, event))

    def test_empty_or_nonfinite_geometry_cannot_prove_sharp_content(self):
        bad = content(source='none')
        bad['sharp'] = True
        with self.assertRaises(ValueError):
            trace.summarize(capture(bad, frame(bad)))
        for value in [0, -1, float('nan'), float('inf')]:
            bad = content()
            bad['page_sources'][0]['quads'][0]['rect'][2] = value
            with self.subTest(value=value), self.assertRaises(ValueError):
                trace.summarize(capture(bad, frame(bad)))

    def test_gaps_missing_end_and_unattributed_frames_are_incomplete(self):
        commit = content()
        normal = capture(commit, frame(commit))
        self.assertFalse(trace.summarize(normal[:-1])['complete'])
        lost = normal[:-1] + [{'kind': 'trace-gap', 'time': 2, 'dropped_records': 2}, normal[-1]]
        self.assertFalse(trace.summarize(lost)['complete'])
        unknown = {'kind': 'frame', 'time': 2, 'frame_seq': 2, 'instance': 'one',
                   'stage': 'scene-queued', 'unattributed': True,
                   'presented': False, 'presented_time': 'unavailable'}
        self.assertFalse(trace.summarize(capture(commit, frame(commit), unknown))['complete'])
        self.assertFalse(trace.summarize(capture())['complete'])

    def test_invalid_time_surface_and_quad_counts_are_rejected(self):
        for patch in [{'time': -1}, {'time': float('nan')}, {'anchor_page': 2}, {'anchor_page_quads': 2}]:
            commit = content()
            commit.update(patch)
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                trace.summarize(capture(commit, frame(commit)))
        commit = content()
        commit['surface']['dpr'] = 0
        with self.assertRaises(ValueError):
            trace.summarize(capture(commit, frame(commit)))

    def test_stream_loader_bounds_nesting_arrays_and_string_allocation(self):
        with tempfile.TemporaryDirectory() as scratch:
            path = Path(scratch) / 'capture.jsonl'
            for value in [{'data': list(range(4097))}, {'data': 'x'*2049}]:
                path.write_text(trace._common.PREFIX + json.dumps(value) + '\n')
                with self.assertRaises(ValueError):
                    trace.load(path)
            nested = 0
            for _ in range(18):
                nested = {'nested': nested}
            path.write_text(trace._common.PREFIX + json.dumps(nested) + '\n')
            with self.assertRaisesRegex(ValueError, 'depth'):
                trace.load(path)
            path.write_bytes(trace._common.PREFIX.encode() + b' '* (trace.MAX_EVENT_BYTES+1))
            with self.assertRaisesRegex(ValueError, '1 MiB'):
                trace.load(path)

    def test_report_creation_never_overwrites_an_existing_file(self):
        commit = content()
        with tempfile.TemporaryDirectory() as scratch:
            path, output = Path(scratch)/'capture.jsonl', Path(scratch)/'protected.pdf'
            path.write_text(''.join(trace._common.PREFIX + json.dumps(r) + '\n' for r in capture(commit, frame(commit))))
            output.write_bytes(b'original bytes')
            result = subprocess.run([sys.executable, str(Path(__file__).with_name('analyze-qt-render-trace.py')), str(path), '--output', str(output)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertEqual(output.read_bytes(), b'original bytes')
            self.assertTrue(trace.summarize(trace.load(path))['complete'])


if __name__ == '__main__':
    unittest.main()
