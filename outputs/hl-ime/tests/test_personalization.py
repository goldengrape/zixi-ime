"""Personal ranking replay; never open the real user's vocabulary."""
import os,sys,tempfile,unittest
from pathlib import Path
sys.path.insert(0,os.getenv('HL_IBUS_DIR',str(Path(__file__).resolve().parents[1]/'ibus')))
from core import Native,UserWords
from composer import Composer

class PersonalTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.native=Native(flags=2)
        self.store=UserWords(self.native,self.temp.name);self.composer=Composer(self.store)
    def tearDown(self): self.store.close();self.native.close();self.temp.cleanup()
    def prepare(self,code):
        c=self.composer;c.reset(clear_context=True);c.keys=code;c.cursor=len(code);c.refresh();return c
    def rank(self,code,word,left=''):
        self.native.reset();return next(i+1 for i,x in enumerate(self.store.query(code,left,45)[0]) if x.text==word and x.used==len(code))
    def test_no_implicit_learning_and_cancel(self):
        c=self.prepare('ni');assert c.items[0].text=='你';assert c.select(0)=='你';self.assertFalse(self.store.path.exists())
        c=self.prepare('ni');c.handle('Escape');self.assertFalse(self.store.path.exists())
        c.set_private(True);self.assertEqual(c.handle('n'),(False,''));self.assertFalse(self.store.path.exists())
    def test_equal_counts_do_not_overwrite_model(self):
        # Two isolated histories, including a newer wrong selection, reproduce the reported conflict.
        for word in ('帮我','帮我','棒我','棒我'): self.assertTrue(self.store.remember('bhwo',word))
        contexts=['','请','你能','能不能','麻烦你','如果你能','我想请你','请你','他们愿意','小王可以','能否','请试着','大家一起','希望能','请问能','我需要你','你应该','如果方便','还可以','继续','一起','有空的话','你可以','是否可以','请您']
        for left in contexts:
            self.native.reset();base=self.native.query('bhwo',left,45)[0]
            self.native.reset();part=self.store.query('bhwo',left,45)[0]
            self.assertEqual(base[0].text,'帮我');self.assertEqual(part[0].text,base[0].text,left)
        # Wrong alone, two selections: still no inversion of any base first candidate.
        self.store.forget('bhwo','帮我')
        for left in contexts:
            self.native.reset();self.assertEqual(self.store.query('bhwo',left,45)[0][0].text,'帮我')
        print('25 contexts × two histories retain 帮我',flush=True)
    def test_common_word_uihb(self):
        contexts=['','有','什么','这个','那','有些','某个','在这种','在那个','我小']
        # Synthetic counts cover one/two accidental choices and the reported
        # 1/2/3 conflict; no actual user database is used for replay.
        for counts in [(0,1,1),(0,2,2),(1,2,3)]:
            self.store.clear()
            for word,n in zip(('时候','时后','是后'),counts):
                for _ in range(n):self.store.remember('uihb',word)
            for left in contexts:
                self.native.reset()
                self.assertEqual(self.store.query('uihb',left,45)[0][0].text,'时候')
        print('uihb 10 contexts × three histories retain 时候',flush=True)
    def test_repeated_selection_outweighs_recency(self):
        for n in range(3):
            c=self.prepare('ni');i=next(i for i,x in enumerate(c.items) if x.text=='尼')
            self.assertNotEqual(i,0);self.assertEqual(c.select(i),'尼')
        c=self.prepare('ni');self.assertEqual(c.items[0].text,'尼')
        i=next(i for i,x in enumerate(c.items) if x.text=='拟');self.assertEqual(c.select(i),'拟')
        self.assertEqual(self.prepare('ni').items[0].text,'尼')
        self.assertEqual(self.store.conn.execute("SELECT times FROM words WHERE word=?",('尼',)).fetchone(),(3,))
        print('three intentional selections beat a newer single alternative',flush=True)
    def test_visible_new_word_frequency_and_reload(self):
        # Outside the visible base list. Form it by selecting the exact single
        # syllable candidates, not by injecting synthetic scores.
        self.native.reset();self.assertNotIn('拟号喔',[x.text for x in self.native.query('nihkwo','',45)[0]])
        c=self.prepare('nihkwo')
        for word in ('拟','号','喔'):
            i=next(i for i,x in enumerate(c.items) if x.text==word and x.used==2)
            c.select(i)
        rows=self.store.conn.execute('SELECT code,word,times FROM words').fetchall()
        self.assertEqual(rows,[('nihkwo','拟号喔',1)])
        ranks=[self.rank('nihkwo','拟号喔')]
        self.assertGreater(ranks[0],1);self.assertLessEqual(ranks[0],5)
        for n in range(2,15):
            c=self.prepare('nihkwo');i=next(i for i,x in enumerate(c.items) if x.text=='拟号喔');self.assertNotEqual(i,0)
            self.assertEqual(c.select(i),'拟号喔');ranks.append(self.rank('nihkwo','拟号喔'))
        self.assertEqual(ranks[-1],1);self.assertTrue(all(a>=b for a,b in zip(ranks,ranks[1:])))
        c=self.prepare('nihkwo');self.assertEqual(c.select(0),'拟号喔')
        self.assertEqual(self.store.conn.execute('SELECT times FROM words').fetchone()[0],14)
        self.store.close();self.native.close();self.native=Native(flags=2);self.store=UserWords(self.native,self.temp.name)
        self.assertEqual(self.rank('nihkwo','拟号喔'),1)
        self.assertTrue(self.store.forget('nihkwo','拟号喔'))
        self.assertEqual(self.store.query('nihkwo','',45)[0][0].text,'你好我')
        print('new word ranks by deliberate selection count:',ranks,flush=True)

if __name__=='__main__':unittest.main()
