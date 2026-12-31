"""Display/decoder-option policy checks, independent of a live IBus session."""
import os
from pathlib import Path
import sys
import unittest
from tempfile import TemporaryDirectory

sys.path.insert(0, os.getenv('HL_IBUS_DIR',str(Path(__file__).resolve().parents[1]/'ibus')))
from core import Choice
from composer import Composer
from settings import Settings,load_settings,save_settings
from engine import (candidate_label,display_width,engine_flags,
                    lookup_orientation,key_name,IBus,LOOKUP_WIDTH_LIMIT)


class PolicyTests(unittest.TestCase):
    def test_no_abbreviation_is_default_not_no_correction(self):
        self.assertEqual(engine_flags({}),2)
        self.assertEqual(engine_flags({'HL_ABBR':'1'}),0)
        self.assertEqual(engine_flags({'HL_ABBR':'0'}),2)
        self.assertEqual(engine_flags({'HL_REPAIR':'0'}),6)

    def test_width_estimate(self):
        self.assertEqual(display_width('a中\u0301'),3)
        self.assertEqual(display_width('Ａ北京'),6)
        self.assertEqual(display_width('e\u0301'),1)
        self.assertEqual(LOOKUP_WIDTH_LIMIT,92)

    def test_short_long_and_current_page(self):
        short=['北京']*9
        long=['微软双拼输入法']*9
        self.assertEqual(lookup_orientation(short),IBus.Orientation.HORIZONTAL)
        self.assertEqual(lookup_orientation(long),IBus.Orientation.VERTICAL)
        self.assertEqual(lookup_orientation(['中'*43]),IBus.Orientation.HORIZONTAL)
        self.assertEqual(lookup_orientation(['中'*44]),IBus.Orientation.VERTICAL)

    def test_settings_roundtrip(self):
        with TemporaryDirectory() as d:
            path=Path(d)/'settings.json'
            self.assertEqual(load_settings(path),Settings())
            expected=Settings(7,'vertical',True,'minus-equal')
            save_settings(expected,path)
            self.assertEqual(load_settings(path),expected)
            path.write_text('{"page_size":7,"layout":"horizontal","abbreviation":true}')
            self.assertEqual(load_settings(path),Settings(7,'horizontal',True,'comma-period'))
            path.write_text('{"page_size":0,"layout":"unknown","abbreviation":12,"paging":"invalid"}')
            self.assertEqual(load_settings(path),Settings())
        self.assertEqual(lookup_orientation(['北京'],'vertical'),IBus.Orientation.VERTICAL)
        self.assertEqual(lookup_orientation(['中'*80],'horizontal'),IBus.Orientation.HORIZONTAL)
        self.assertEqual(engine_flags({},abbreviation=True),0)
        self.assertEqual(engine_flags({},abbreviation=False),2)

    def test_paging_edges_without_model(self):
        composer=Composer(None,page_size=5)
        # Single-page candidates must never commit on the paging keys.
        composer.keys='ni'
        composer.cursor=2
        composer.items=[Choice('你',2)]
        for key in (',','.','，','。','Page_Up','Page_Down'):
            self.assertEqual(composer.handle(key),(True,''))
            self.assertEqual((composer.keys,composer.selected),('ni',0))
        # No candidates means normal punctuation, not a consumed page key.
        composer.items=[]
        self.assertEqual(composer.handle(','),(True,'ni，'))
        self.assertEqual(composer.handle('.'),(True,'。'))
        composer.numeric=True
        self.assertEqual(composer.handle('.'),(False,''))
        composer.ascii=True
        self.assertEqual(composer.handle(','),(False,''))
        self.assertEqual(composer.handle('.'),(False,''))
        for char in ('，','。'):
            self.assertEqual(key_name(IBus.unicode_to_keyval(char)),char)

    def test_labels_preserve_word_and_kind_semantics(self):
        self.assertEqual(candidate_label(Choice('你',1,1)),'你')
        self.assertEqual(candidate_label(Choice('你',2,4)),'你▸')
        self.assertEqual(candidate_label(Choice('你好',4,0)),'你好')
        self.assertEqual(candidate_label(Choice('你好',4,2)),'你好  〔纠〕')


if __name__=='__main__':
    unittest.main()
