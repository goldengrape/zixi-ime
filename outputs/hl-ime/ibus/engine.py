#!/usr/bin/python3
"""User-session IBus engine. Nothing is sent to a network service."""
import os
import subprocess
from pathlib import Path
import signal
import sys
import unicodedata

import gi
gi.require_version('IBus', '1.0')
from gi.repository import GLib, IBus

from core import Native, UserWords
from composer import Composer, HINT
from settings import load_settings

NAME='hl-mspy'
BUS_NAME='org.freedesktop.IBus.HLMSPY'
TEXT=IBus.Text.new_from_string
MOD=IBus.ModifierType
STORE=None
ACTIVE_FLAGS=None
# Estimated half-width columns, including a candidate number and spacing.
# Only the visible page governs orientation; hidden candidates must not
# force short visible words into a vertical layout.
LOOKUP_WIDTH_LIMIT=92


def candidate_label(item):
    if item.kind==4:
        return item.text+'▸'
    mark=None if item.kind==1 else HINT.get(item.kind)
    return item.text+('  〔'+mark+'〕' if mark else '')


def display_width(text):
    return sum(0 if unicodedata.category(c) in ('Mn','Me','Cf') else
               2 if unicodedata.east_asian_width(c) in ('W','F') else 1
               for c in text)


def lookup_orientation(labels,layout='auto'):
    if layout=='horizontal':
        return IBus.Orientation.HORIZONTAL
    if layout=='vertical':
        return IBus.Orientation.VERTICAL
    wide=sum(display_width(label)+5 for label in labels)>LOOKUP_WIDTH_LIMIT
    return IBus.Orientation.VERTICAL if wide else IBus.Orientation.HORIZONTAL


def engine_flags(env=os.environ,abbreviation=None):
    # Abbreviation/mixed shorthand is opt-in; correction is independent.
    if abbreviation is None:
        abbreviation=env.get('HL_ABBR')=='1'
    return (int(env.get('HL_FUZZY')=='1') | (2 if not abbreviation else 0)
            | (4 if env.get('HL_REPAIR')=='0' else 0) | (8 if env.get('HL_FAST')=='1' else 0))


def is_private(purpose,hints):
    secret={IBus.InputPurpose.PASSWORD,getattr(IBus.InputPurpose,'PIN',-1)}
    mask=int(getattr(IBus.InputHints,'PRIVATE',0)) | int(getattr(IBus.InputHints,'HIDDEN_TEXT',0))
    return purpose in secret or bool(int(hints)&mask)


def key_name(keyval):
    if 33<=keyval<=126:
        return chr(keyval)
    char=IBus.keyval_to_unicode(keyval)
    if char in ('，','。'):
        return char
    return IBus.keyval_name(keyval) or 'Unknown'


class HLMSPY(IBus.Engine):
    __gtype_name__='HLMSPYEngine'

    def __init__(self,*args,**kwargs):
        super().__init__(*args,**kwargs)
        self.settings=load_settings()
        self.s=Composer(STORE,page_size=self.settings.page_size,paging=self.settings.paging)
        self.visible=False
        self.table=None
        self.shown=None

    def _apply_settings(self):
        global ACTIVE_FLAGS
        # Change only between compositions; never invalidate visible candidates.
        if self.s.keys:
            return
        settings=load_settings()
        flags=engine_flags(abbreviation=settings.abbreviation)
        if flags!=ACTIVE_FLAGS:
            native=Native(flags=flags)
            old=STORE.native
            STORE.native=native
            STORE.reload()
            old.close()
            ACTIVE_FLAGS=flags
        self.settings=settings
        self.s.page_size=settings.page_size
        self.s.paging=settings.paging

    def _properties(self):
        props=IBus.PropList()
        for name,label,tip,on in [
                ('mode','英' if self.s.ascii else '中','中英文切换（单按 Shift）',not self.s.ascii),
                ('punct','中文标点','切换中文标点',self.s.punctuation)]:
            state=IBus.PropState.CHECKED if on else IBus.PropState.UNCHECKED
            prop=IBus.Property.new(name,IBus.PropType.TOGGLE,TEXT(label),'',TEXT(tip),
                                   not self.s.private,True,state,None)
            prop.set_symbol(TEXT(label))
            props.append(prop)
        props.append(IBus.Property.new('settings',IBus.PropType.NORMAL,TEXT('设置…'),'',
            TEXT('候选数量、排列和简拼'),not self.s.private,True,IBus.PropState.UNCHECKED,None))
        self.register_properties(props)

    def _clear(self):
        if self.visible:
            self.update_preedit_text(TEXT(''),0,False)
            self.hide_lookup_table()
            self.hide_auxiliary_text()
        self.table=self.shown=None
        self.visible=False

    def _display(self,commit=''):
        s=self.s
        # Clear stale preedit before sending a commit so a synchronous client
        # cannot see both the remaining composition and its committed copy.
        if not s.keys:
            self._clear()
        if commit:
            self.commit_text(TEXT(commit))
        if not s.keys:
            return
        self.visible=True
        pre=TEXT(s.preedit)
        pre.append_attribute(IBus.AttrType.UNDERLINE,IBus.AttrUnderline.SINGLE,0,len(s.preedit))
        self.update_preedit_text(pre,len(s.fixed)+s.cursor,True)
        if s.items:
            if self.shown is not s.items:
                self.table=IBus.LookupTable.new(s.page_size,0,True,True)
                for item in s.items:
                    self.table.append_candidate(TEXT(candidate_label(item)))
                self.shown=s.items
            visible=s.items[s.page*s.page_size:(s.page+1)*s.page_size]
            self.table.set_orientation(lookup_orientation([candidate_label(item) for item in visible],self.settings.layout))
            self.table.set_cursor_pos(s.selected)
            self.update_lookup_table_fast(self.table,True)
        else:
            self.hide_lookup_table()
        aux=[]
        if s.items and any(item.kind==1 for item in visible):
            aux.append('音节未完')
        if s.items and any(item.kind==4 for item in visible):
            aux.append('▸ 分段')
        if s.hint:
            aux.append('Tab  '+s.hint)
        if s.items and len(s.items)>s.page_size:
            aux.append(f'{s.page+1}/{(len(s.items)+s.page_size-1)//s.page_size}')
        if aux:
            self.update_auxiliary_text(TEXT('     '.join(aux)),True)
        else:
            self.hide_auxiliary_text()

    def do_process_key_event(self,keyval,keycode,state):
        if self.s.private:
            return False
        if not self.s.keys and not state & MOD.RELEASE_MASK:
            self._apply_settings()
        key=key_name(keyval)
        had_keys=bool(self.s.keys)
        was_ascii=self.s.ascii
        handled,text=self.s.handle(key,release=bool(state & MOD.RELEASE_MASK),
            ctrl=bool(state & MOD.CONTROL_MASK),
            alt=bool(state & (MOD.MOD1_MASK|MOD.SUPER_MASK|MOD.MOD4_MASK|MOD.META_MASK)),
            shift=bool(state & MOD.SHIFT_MASK),caps=bool(state & MOD.LOCK_MASK))
        if handled or text or (had_keys and not self.s.keys):
            self._display(text)
        if was_ascii != self.s.ascii:
            self._properties()
        return handled

    def do_candidate_clicked(self,index,button,state):
        if button==1 and not self.s.private and 0<=index<self.s.page_size:
            self._display(self.s.select(self.s.page*self.s.page_size+index))

    def do_page_up(self):
        self.s.page_by(-1)
        self._display()

    def do_page_down(self):
        self.s.page_by(1)
        self._display()

    def do_cursor_up(self):
        self.s.move(-1)
        self._display()

    def do_cursor_down(self):
        self.s.move(1)
        self._display()

    def do_property_activate(self,name,state):
        if self.s.private:
            return
        if name=='mode':
            self._display(self.s.toggle())
        elif name=='punct':
            self.s.punctuation=not self.s.punctuation
        elif name=='settings':
            subprocess.Popen([sys.executable,'-B','-s',str(Path(__file__).with_name('settings.py'))],
                             start_new_session=True)
        self._properties()

    def do_reset(self):
        self.s.reset(clear_context=True)
        self._clear()

    def do_set_content_type(self,purpose,hints):
        previous=self.s.private
        self.s.set_private(is_private(purpose,hints))
        if self.s.private:
            self._clear()
        elif previous:
            self.get_surrounding_text()
        if previous!=self.s.private:
            self._properties()

    def do_set_surrounding_text(self,text,cursor_index,anchor_pos):
        if not self.s.private and not self.s.ascii:
            i=min(cursor_index,anchor_pos)
            self.s.surrounding(text.get_text()[max(0,i-24):i])

    def do_focus_in(self):
        self._apply_settings()
        self._properties()
        if not self.s.private:
            self.get_surrounding_text()

    def do_focus_out(self):
        self.do_reset()

    def do_enable(self):
        if not self.s.private:
            self.get_surrounding_text()

    def do_disable(self):
        self.do_reset()


def main():
    global STORE,ACTIVE_FLAGS
    IBus.init()
    bus=IBus.Bus.new()
    if not bus.is_connected():
        raise SystemExit('无法连接 IBus 会话')
    ACTIVE_FLAGS=engine_flags(abbreviation=load_settings().abbreviation)
    native=Native(flags=ACTIVE_FLAGS)
    STORE=UserWords(native,enabled=os.getenv('HL_LEARN','1')!='0')
    loop=GLib.MainLoop()
    bus.connect('disconnected',lambda *_:loop.quit())
    try:
        from gi.repository import GLibUnix
        add_signal=GLibUnix.signal_add
    except (ImportError,ValueError):
        add_signal=GLib.unix_signal_add
    add_signal(GLib.PRIORITY_DEFAULT,signal.SIGTERM,loop.quit)
    factory=IBus.Factory.new(bus.get_connection())
    factory.add_engine(NAME,HLMSPY.__gtype__)
    if '--ibus' in sys.argv:
        bus.request_name(BUS_NAME,0)
    else:
        # Registration for local tests on an isolated IBus address.
        component=IBus.Component.new(BUS_NAME,'启发式微软双拼','3.0','Not declared',
                                     'HL-IME','','','')
        component.add_engine(IBus.EngineDesc.new(NAME,'启发双拼','微软双拼','zh_CN',
                                                 'Not declared','HL-IME','','us'))
        if not bus.register_component(component):
            raise SystemExit('IBus 临时注册失败')
    try:
        loop.run()
    finally:
        STORE.close()
        STORE.native.close()


if __name__=='__main__':
    main()
