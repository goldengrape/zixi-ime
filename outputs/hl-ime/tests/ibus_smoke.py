#!/usr/bin/python3
"""Exercise real IBus input-context signals on the isolated test bus only."""
import os
import re
from pathlib import Path
import subprocess
import sys
import time
import gi
gi.require_version('IBus','1.0')
from gi.repository import GLib,IBus

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,os.getenv("HL_IBUS_DIR",str(ROOT/"ibus")))
from settings import Settings,save_settings
if os.environ.get('HL_ISOLATED_TEST')!='yes' or not os.environ.get('IBUS_ADDRESS','').endswith('/hltest.sock'):
    raise SystemExit('Run tests/ibus-smoke.sh instead of connecting to the desktop.')
ctx=GLib.MainContext.default()


def spin(seconds=.03,until=None):
    stop=time.monotonic()+seconds
    while time.monotonic()<stop:
        while ctx.pending():
            ctx.iteration(False)
        if until and until():
            return True
        time.sleep(.002)
    return False


def check(bus):
    ic=bus.create_input_context('hl-test')
    committed,preedit,candidates,orientations,positions,auxiliary=[],[],[],[],[],[]
    # Keep the GI wrapper alive through the end of each signal emission.
    signal_refs=[]
    def retain(t):
        signal_refs.append(t)
        return t
    ic.connect('commit-text',lambda obj,t: committed.append(retain(t).get_text()))
    ic.connect('update-preedit-text',lambda obj,t,c,v:preedit.append((retain(t).get_text(),c,v)))
    def on_lookup(obj,t,v):
        retain(t)
        size=t.get_page_size()
        start=(t.get_cursor_pos()//size)*size
        candidates.append([t.get_candidate(j).get_text() for j in range(start,min(start+size,t.get_number_of_candidates()))])
        orientations.append(t.get_orientation())
        positions.append((t.get_cursor_pos(),size,t.get_number_of_candidates()))
    ic.connect('update-lookup-table',on_lookup)
    ic.connect('update-auxiliary-text',lambda obj,t,v:auxiliary.append(retain(t).get_text()))
    cap=IBus.Capabilite
    ic.set_capabilities(cap.PREEDIT_TEXT|cap.LOOKUP_TABLE|cap.AUXILIARY_TEXT|cap.FOCUS|cap.SURROUNDING_TEXT)
    ic.focus_in()
    spin(.08)
    assert IBus.get_address()==os.environ['IBUS_ADDRESS']
    assert bus.set_global_engine('hl-mspy')
    spin(.1)
    ic.set_engine('hl-mspy')
    if not spin(8,lambda:ic.get_engine() and ic.get_engine().get_name()=='hl-mspy'):
        raise RuntimeError(('Could not set the isolated input context engine',ic.get_engine(),bus.get_global_engine()))
    spin(.1)

    def key(s,handled=True,state=0):
        v=IBus.unicode_to_keyval(s) if len(s)==1 else IBus.keyval_from_name(s)
        ok=ic.process_key_event(v,0,state)
        spin(.006)
        signal_refs.clear()
        assert bool(ok)==handled,(s,ok,handled)
    def enter(code,expected,orientation,paging=False):
        for k in code:
            key(k)
        assert preedit[-1][0]==code,preedit[-1]
        assert candidates[-1][0].split('  〔')[0]==expected,candidates[-1]
        assert orientations[-1]==orientation,orientations[-1]
        assert positions[-1][1]==5
        assert not any('〔简拼〕' in c for c in candidates[-1])
        if paging:
            first=candidates[-1][:]
            count=positions[-1][2]
            assert count>5
            key('.')
            assert positions[-1][:2]==(5,5)
            assert positions[-1][2]==count
            key(',')
            assert positions[-1]==(0,5,count)
            assert candidates[-1]==first
            assert orientations[-1]==orientation
        key('space')
        assert committed[-1]==expected,committed
        print('OK',code,expected)

    enter('wzrrudpnuurufa','微软双拼输入法',IBus.Orientation.VERTICAL,paging=True)
    key(',')
    assert committed[-1]=='，'
    key('.')
    assert committed[-1]=='。'
    enter('bzj;','北京',IBus.Orientation.HORIZONTAL,paging=True)
    key('n')
    key('i')
    key('Escape')
    assert not preedit[-1][2]
    before=len(committed)
    for purpose,hints in [(IBus.InputPurpose.PASSWORD,0),(IBus.InputPurpose.FREE_FORM,IBus.InputHints.PRIVATE)]:
        ic.set_content_type(purpose,hints)
        spin(.08)
        key('n',False)
        key('i',False)
        key('space',False)
        assert len(committed)==before
    ic.set_content_type(IBus.InputPurpose.FREE_FORM,0)
    spin(.08)
    enter('nihk','你好',IBus.Orientation.HORIZONTAL)
    # A digit selects the displayed candidate on the next page, not the
    # same digit on the first page; exact single syllable consumes all keys.
    key('n')
    assert orientations[-1]==IBus.Orientation.HORIZONTAL
    assert candidates[-1][0]=='你'
    key('i')
    key('.')
    assert positions[-1][0]==5 and positions[-1][1]==5
    expected=candidates[-1][0]
    assert '〔' not in expected and '▸' not in expected
    key('1')
    assert committed[-1]==expected,(committed,expected)
    # Changing settings must not discard any hidden candidates or reorder them.
    def all_pages(size):
        # IBus's fast D-Bus update transmits a window of neighboring pages.
        # The auxiliary page counter indicates the complete candidate pool.
        match=re.search(r'(\d+)/(\d+)$',auxiliary[-1])
        assert match and int(match[1])==1,auxiliary[-1]
        pages=int(match[2])
        words=candidates[-1][:]
        for page in range(2,pages+1):
            key('.')
            assert auxiliary[-1].endswith(f'{page}/{pages}'),auxiliary[-1]
            words.extend(candidates[-1])
        key('.')
        assert auxiliary[-1].endswith(f'1/{pages}'),auxiliary[-1]
        assert candidates[-1]==words[:size]
        return words
    key('n'); key('i')
    complete5=all_pages(5)
    key('Escape')
    save_settings(Settings(9,'vertical',False))
    key('n'); key('i')
    assert positions[-1][:2]==(0,9),positions[-1]
    assert orientations[-1]==IBus.Orientation.VERTICAL
    complete9=all_pages(9)
    assert complete9==complete5,(len(complete9),len(complete5))
    print('Complete ordered candidate pool identical at 5/9:',len(complete5))
    save_settings(Settings(7,'horizontal',True,'minus-equal'))
    # The existing composition continues with its old preferences.
    key('.')
    assert positions[-1][:2]==(9,9)
    assert orientations[-1]==IBus.Orientation.VERTICAL
    key('Escape')
    for k in 'wzg': key(k)
    assert positions[-1][1]==7
    assert orientations[-1]==IBus.Orientation.HORIZONTAL
    assert any('〔简拼〕' in c for c in candidates[-1]),candidates[-1]
    before=len(committed)
    key('=')
    assert len(committed)==before and preedit[-1][0]=='wzg'
    key('-')
    key('Escape')
    for k in 'nihk': key(k)
    key(',')
    assert committed[-1]=='你好，',committed[-1]
    key('.')
    assert committed[-1]=='。'
    save_settings(Settings(5,'auto',False,'pageup-pagedown'))
    key('n'); key('i')
    before=len(committed)
    initial=candidates[-1][:]
    key('Page_Down')
    assert candidates[-1]!=initial and len(committed)==before
    key('Page_Up')
    assert candidates[-1]==initial and len(committed)==before
    key('Escape')
    for k in 'nihk': key(k)
    key('.')
    assert committed[-1]=='你好。',committed[-1]
    save_settings(Settings())
    key('n'); key('i')
    initial=candidates[-1][:]
    before=len(committed)
    key('。')
    assert candidates[-1]!=initial and preedit[-1][0]=='ni' and len(committed)==before
    key('，')
    assert candidates[-1]==initial and preedit[-1][0]=='ni'
    key('Page_Down')
    assert candidates[-1]!=initial
    key('Page_Up')
    assert candidates[-1]==initial and len(committed)==before
    key('Escape')
    key('Shift_L',False)
    key('Shift_L',True,IBus.ModifierType.RELEASE_MASK)
    key(',',False); key('.',False)
    assert len(committed)==before
    key('Shift_L',False)
    key('Shift_L',True,IBus.ModifierType.RELEASE_MASK)
    for k in 'wzg': key(k)
    assert positions[-1][1]==5
    assert not any('〔简拼〕' in c for c in candidates[-1])
    key('.')
    assert not any('〔简拼〕' in c for c in candidates[-1])
    key('Escape')
    # Check that correction still exists after turning abbreviation off again.
    for k in 'wzrrudpnuurufa': key(k)
    key('.')
    assert any('〔纠〕' in c for c in candidates[-1]),candidates[-1]
    key('Escape')
    ic.focus_out()
    print('IBus settings 5/7/9, live safe application, order/count, orientation, abbreviation and correction OK')
    print('IBus configurable page keys, both punctuation keysyms, PageUp/PageDown, number selection and English punctuation OK')
    print('IBus adaptive layout / page selection / commit / punctuation / reset / private fields OK')


def main():
    IBus.init()
    bus=IBus.Bus.new()
    assert spin(3,bus.is_connected),'test bus unavailable'
    proc=None
    try:
        if '--registered' not in sys.argv:
            proc=subprocess.Popen(['/usr/bin/python3',ROOT/'ibus/engine.py'],stderr=subprocess.PIPE)
            assert spin(6,lambda:any(e.get_name()=='hl-mspy' for e in bus.list_active_engines())), 'registration failed'
        else:
            assert any(e.get_name()=='hl-mspy' for e in bus.list_engines()), 'XML not discovered'
        check(bus)
    finally:
        if proc:
            proc.terminate()
            proc.wait(timeout=5)
            log=proc.stderr.read()
            if log: print('engine stderr',log.decode(),file=sys.stderr)


if __name__=='__main__':
    main()
