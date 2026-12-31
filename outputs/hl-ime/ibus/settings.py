"""Small local settings file and GTK 3 desktop editor for HL-IME."""
from dataclasses import asdict, dataclass
import json
import os
from pathlib import Path
from tempfile import NamedTemporaryFile

from core import data_dir


@dataclass(frozen=True)
class Settings:
    page_size: int = 5
    layout: str = 'auto'
    abbreviation: bool = False
    paging: str = 'comma-period'


def config_path():
    return data_dir()/'settings.json'


def load_settings(path=None):
    default = Settings(abbreviation=os.getenv('HL_ABBR')=='1')
    try:
        data = json.loads(Path(path or config_path()).read_text())
        if not isinstance(data,dict):
            return default
    except (OSError,ValueError):
        return default
    page,layout,abbr,paging=(data.get(k) for k in ('page_size','layout','abbreviation','paging'))
    return Settings(page if type(page) is int and page in (5,7,9) else 5,
                    layout if layout in ('auto','horizontal','vertical') else 'auto',
                    abbr if type(abbr) is bool else default.abbreviation,
                    paging if paging in ('comma-period','minus-equal','pageup-pagedown') else 'comma-period')


def save_settings(settings,path=None):
    path=Path(path or config_path())
    path.parent.mkdir(mode=0o700,parents=True,exist_ok=True)
    # One rename lets an active engine see either the old or new preferences.
    with NamedTemporaryFile(mode='w',encoding='utf-8',dir=path.parent,delete=False) as f:
        tmp=Path(f.name)
        json.dump(asdict(settings),f)
    try:
        os.replace(tmp,path)
    finally:
        tmp.unlink(missing_ok=True)


def build_dialog(settings):
    import gi
    gi.require_version('Gtk','3.0')
    from gi.repository import Gtk
    dlg=Gtk.Dialog(title='启发双拼设置')
    dlg.set_default_size(440,-1)
    dlg.set_border_width(14)
    dlg.add_button('取消',Gtk.ResponseType.CANCEL)
    dlg.add_button('保存',Gtk.ResponseType.OK)
    dlg.set_default_response(Gtk.ResponseType.OK)
    grid=Gtk.Grid(column_spacing=24,row_spacing=14,margin=12)
    dlg.get_content_area().add(grid)
    def combo(row,title,choices,active):
        label=Gtk.Label(label=title,xalign=0)
        value=Gtk.ComboBoxText()
        for k,v in choices:
            value.append(str(k),v)
        value.set_active_id(str(active))
        value.set_hexpand(True)
        grid.attach(label,0,row,1,1)
        grid.attach(value,1,row,1,1)
        return value
    page=combo(0,'每页候选数',[(n,str(n)+' 个') for n in (5,7,9)],settings.page_size)
    layout=combo(1,'候选排列',[('auto','自动（短词横排，长句竖排）'),
                              ('horizontal','始终横排'),('vertical','始终竖排')],settings.layout)
    paging=combo(2,'翻页键',[('comma-period','， / 。 （逗号 / 句号）'),
                             ('minus-equal','- / = （减号 / 等号）'),
                             ('pageup-pagedown','仅 PageUp / PageDown')],settings.paging)
    abbr=Gtk.CheckButton(label='启用声母简拼和混输')
    abbr.set_active(settings.abbreviation)
    grid.attach(abbr,0,3,2,1)
    note=Gtk.Label(label='PageUp / PageDown 始终可用。候选确认后输入标点。\n完整双拼和错键纠错保留，设置在下一次输入生效。',xalign=0)
    note.set_line_wrap(True)
    grid.attach(note,0,4,2,1)
    dlg.show_all()
    return dlg,lambda:Settings(int(page.get_active_id()),layout.get_active_id(),abbr.get_active(),paging.get_active_id())


def main():
    import gi
    gi.require_version('Gtk','3.0')
    from gi.repository import Gtk
    dlg,read=build_dialog(load_settings())
    if dlg.run()==Gtk.ResponseType.OK:
        try:
            save_settings(read())
        except OSError as e:
            err=Gtk.MessageDialog(transient_for=dlg,modal=True,
                                  message_type=Gtk.MessageType.ERROR,
                                  buttons=Gtk.ButtonsType.OK,text='无法保存设置')
            err.format_secondary_text(str(e))
            err.run()
            err.destroy()
    dlg.destroy()


if __name__=='__main__':
    main()
