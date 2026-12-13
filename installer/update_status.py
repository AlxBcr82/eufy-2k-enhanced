"""Saved update checkpoints only. Never connects to or changes a camera."""
import shlex
from pathlib import Path
from common import load,private_dir,require
from control import alias

ATTEMPTS={
    'preparing-trigger':'Dispatch preparation was interrupted. Recovery review is required before another update.',
    'local-executor-starting':'Local update executor startup was requested. Dispatch is not confirmed; keep power connected and inspect recovery records before another update.',
    'watchdog-handoff-requested':'Watchdog handoff was requested. Keep power connected; recovery review is required.',
    'pre-trigger-failed-reboot-requested':'Dispatch failed before the trigger and a reboot was requested. Recovery review is required.',
    'trigger-dispatching':'Update was dispatched or may have been dispatched. Resume verifies it; it never resends firmware.',
    'verified':'The saved update passed firmware and startup verification.',
    'stock-network-confirmed':'Stock firmware was restored: the camera answered on the network with our SSH port closed. Its firmware was not read back.',
    'superseded':'The installed image failed start-up and the camera fell back. The record is kept; the next update starts a new session.',
}

VERIFICATION_STAGES={
    'waiting-reboot':'Waiting to verify a new camera boot.',
    'checking-clock':'Checking the camera clock on the new boot.',
    'checking-startup':'Checking streaming startup.',
    'reading-firmware':'Reading back installed firmware.',
    'checking-final-health':'Checking streaming health after firmware readback.',
    'checking-updater-block':'Checking that updater blocking was preserved.',
    'complete':'Verification completed.',
}

def describe(root,camera,state=None):
    root=private_dir(root);camera=alias(camera)
    path=root/(camera+'.json')
    require(path.exists(),'Camera is not enrolled. Use eufyctl list to see saved names.')
    target=load(path)
    require(target.get('schema')==1 and isinstance(target.get('identity_sha256'),str) and len(target['identity_sha256'])==64,
            'Invalid saved camera identity. Inspect enrollment before using update records.')
    command=['./eufyctl']
    if root!=Path.home()/'.config/eufyctl':command+=['--config-dir',str(root)]
    command+=['update',camera]
    result={'camera':camera,'camera_contacted':False,'reachability_checked':False,
            'payload_integrity_checked':False,'recorded':False,'phase':'none'}
    if state is None:
        index=root/'updates'/(camera+'.json')
        if not index.exists():
            return {**result,'resume_command':shlex.join(command),'message':'No update session is recorded for this camera.'}
        entry=load(index)
        require(entry.get('schema')==1 and entry.get('identity_sha256')==target.get('identity_sha256'),
                'Saved update index belongs to a different camera.')
        state=Path(entry['state'])
    else:
        command+=['--state',str(Path(state).absolute())]
    try:state=private_dir(state)
    except FileNotFoundError:
        return {**result,'recorded':True,'phase':'missing-state','message':'The saved update directory is missing. Restore it before attempting another update.','resume_command':None}
    record=load(state/'root-update.json')
    require(record.get('identity_sha256')==target.get('identity_sha256'),'Saved update belongs to a different camera.')
    result.update(recorded=True,state=str(state),resume_command=shlex.join(command))
    attempt=state/'root-update-attempt.json'
    if attempt.exists():
        saved=load(attempt)
        phase=saved.get('phase')
        result['phase']=phase if phase in ATTEMPTS else 'unknown-attempt'
        result['message']=ATTEMPTS.get(phase,'Unrecognized attempt checkpoint. Inspect recovery records; do not start another update.')
        result['last_update_verified']=phase=='verified'
        stage=saved.get('verification_stage')
        if phase=='trigger-dispatching' and stage in VERIFICATION_STAGES and stage!='complete':
            result['verification_stage']=stage
            result['message']+=' Last verification checkpoint: '+VERIFICATION_STAGES[stage]+' Verification is still pending. Resolve the interruption before resuming.'

        if phase not in ('verified','trigger-dispatching','superseded'):result['resume_command']=None
        # A dispatched stock restore is finished by uninstall, which takes no --state.
        if phase=='trigger-dispatching' and saved.get('stock') is True:
            # uninstall follows the camera's index, so only name it when the index is this session.
            index=root/'updates'/(camera+'.json')
            indexed=index.exists() and Path(load(index).get('state','')).absolute()==Path(state).absolute()
            base=['./eufyctl']+([] if root==Path.home()/'.config/eufyctl' else ['--config-dir',str(root)])
            result['resume_command']=shlex.join(base+['uninstall',camera]) if indexed else None
            result['message']=('A stock restore was dispatched and is not confirmed. Resume checks it; it never resends firmware.' if indexed else
                               'A stock restore was dispatched from this session, which is not the one recorded for the camera. Reconcile the records by hand; do not start another restore.')
        # The next update is a new session: the superseded one is not resumed by path.
        if phase=='superseded':
            # The camera is still on the fallback boot that was inspected; a plain update would refuse it.
            boot=(saved.get('superseded') or {}).get('boot')
            base=command[:command.index('--state')] if '--state' in command else command
            result['resume_command']=shlex.join(base+['--from-fallback',boot[:8]]) if isinstance(boot,str) and len(boot)==36 else None
    else:
        phase=record.get('phase')
        result['phase']=phase if phase in ('created','prepared') else 'unknown-preparation'
        result['message']=('Payloads were prepared. Resume asks to update, then rechecks them.' if phase=='prepared'
                           else 'Preparation is incomplete. Resume to continue.' if phase=='created'
                           else 'Unrecognized preparation checkpoint. Inspect the saved session.')
        if phase not in ('created','prepared'):result['resume_command']=None
        result['last_update_verified']=False
        pause=state/'recording-pause.json'
        if pause.exists():
            result['recording_may_be_paused']=True
            result['message']+=' SD recording may be paused. Resume the update, or use eufyctl reboot to restore normal recording. This local receipt does not establish the current camera state.'
    return result
