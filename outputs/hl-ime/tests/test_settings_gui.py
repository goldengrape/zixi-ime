"""Run the real GTK editor and change its widgets; no user data."""
import os
import subprocess
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0,os.getenv('HL_IBUS_DIR',str(Path(__file__).resolve().parents[1]/'ibus')))
import settings
import gi
gi.require_version('Gtk','3.0')
from gi.repository import Gtk,GLib


def widgets(w,typ):
    out=[w] if isinstance(w,typ) else []
    if isinstance(w,Gtk.Container):
        for child in w.get_children():
            out.extend(widgets(child,typ))
    return out


with TemporaryDirectory() as d:
    os.environ['XDG_DATA_HOME']=d
    original=settings.build_dialog
    def select(s):
        assert s==settings.Settings()
        dlg,read=original(s)
        def change():
            combos=widgets(dlg,Gtk.ComboBoxText)
            assert len(combos)==3
            next(c for c in combos if c.get_active_id()=='5').set_active_id('7')
            next(c for c in combos if c.get_active_id()=='auto').set_active_id('vertical')
            next(c for c in combos if c.get_active_id()=='comma-period').set_active_id('minus-equal')
            widgets(dlg,Gtk.CheckButton)[0].set_active(True)
            dlg.response(Gtk.ResponseType.OK)
            return False
        GLib.idle_add(change)
        return dlg,read
    settings.build_dialog=select
    settings.main()
    expected=settings.Settings(7,'vertical',True,'minus-equal')
    assert settings.load_settings()==expected
    # Read in an entirely new interpreter to confirm persisted process state.
    subprocess.run([sys.executable,'-B','-c',
        "import sys;sys.path.insert(0,sys.argv[1]);from settings import *;assert load_settings()==Settings(7,'vertical',True,'minus-equal')",
        str(Path(settings.__file__).parent)],check=True)
    def reopen(s):
        assert s==expected
        dlg,read=original(s)
        assert read()==expected
        GLib.idle_add(lambda: (dlg.response(Gtk.ResponseType.CANCEL),False)[1])
        return dlg,read
    settings.build_dialog=reopen
    settings.main()
    assert settings.load_settings()==expected
print('GTK settings: actual widget selection, save, reopen, cancel and persistence OK')
