"""The composition state machine, also used for IBus-free keystroke tests."""
from __future__ import annotations

from core import Choice, context_tail

PUNCT = dict(zip(',./?;:!()<>[]\\~^$',
                 ('，','。','、','？','；','：','！','（','）','《','》','【','】','、','～','……','￥')))
MODIFIERS={'Control_L','Control_R','Super_L','Super_R','Alt_L','Alt_R','Caps_Lock'}
HINT={1:'简',2:'纠',3:'简拼',4:'分段',5:'个人'}
PAGE_KEYS={
    'comma-period':((',', '，'), ('.', '。')),
    'minus-equal':(('-',), ('=',)),
    'pageup-pagedown':((),()),
}


class Composer:
    def __init__(self, store, page_size=9, paging='comma-period'):
        self.store=store
        self.page_size=min(max(5,page_size),9)
        self.paging=paging
        self.ascii=False
        self.punctuation=True
        self.private=False
        self.shift=None
        self.context=''
        self.numeric=False
        self.quotes={'"':False,"'":False}
        self.reset()

    def reset(self, clear_context=False):
        self.keys=''
        self.cursor=0
        self.selected=0
        self.parts=[]
        self.items=[]
        self.hint=''
        self.undo_ready=False
        self.shift=None
        if clear_context:
            self.context=''
            self.numeric=False
            self.quotes={'"':False,"'":False}
            self.store.native.reset()

    def set_private(self, private):
        if self.private != bool(private):
            self.private=bool(private)
            self.reset(True)

    def surrounding(self, text):
        if not self.private and not self.keys:
            self.context=context_tail(text)
            self.numeric=bool(text and text[-1].isascii() and text[-1].isdigit())

    @property
    def fixed(self):
        return ''.join(text for code,text,remember in self.parts)

    @property
    def active(self):
        return self.keys[:self.cursor] if self.cursor else self.keys

    @property
    def preedit(self):
        return self.fixed+self.keys

    @property
    def page(self):
        return self.selected//self.page_size

    def refresh(self):
        self.selected=0
        self.items,self.hint=[], ''
        if not self.keys:
            return
        query=self.active
        # Leave all of the rare-character table reachable from a complete syllable.
        limit=1024 if len(query)==2 else 45
        self.items,self.hint=self.store.query(query,self.context+self.fixed,limit)
        if len(query)!=len(self.keys):
            self.hint=''

    def move(self, amount):
        if self.items:
            self.selected=(self.selected+amount)%len(self.items)

    def page_by(self, amount):
        if not self.items: return
        pages=(len(self.items)+self.page_size-1)//self.page_size
        self.selected=((self.page+amount)%pages)*self.page_size

    def _commit(self, text):
        self.context=context_tail(self.context+text)
        self.numeric=bool(text and text[-1].isascii() and text[-1].isdigit())
        self.reset()
        return text

    def select(self, index=None):
        if index is None: index=self.selected
        if not self.keys or not (0<=index<len(self.items)): return ''
        item=self.items[index]
        if not 0<item.used<=len(self.keys): return ''
        code=self.keys[:item.used]
        remember=bool(item.kind in (0,4,5) and item.used==2*len(item.text)
                       and (index!=0 or self.parts))
        self.parts.append((code,item.text,bool(remember)))
        self.keys=self.keys[item.used:]
        self.cursor=len(self.keys)
        if self.keys:
            self.refresh()
            self.undo_ready=True
            return ''
        word=self.fixed
        combined=''.join(k for k,_,_ in self.parts)
        # No learning before final confirmation, during cancellation, or on
        # ordinary first-candidate sentences. Never persist the surrounding text.
        if len(self.parts)>1 and all(len(k)==2*len(t) for k,t,_ in self.parts):
            self.store.remember(combined,word)
        elif remember:
            self.store.remember(code,item.text)
        return self._commit(word)

    def finish(self):
        if not self.keys: return ''
        if self.cursor!=len(self.keys):
            self.cursor=len(self.keys)
            self.refresh()
        if self.items and self.items[self.selected].used==len(self.keys):
            return self.select()
        if self.items and self.items[0].used==len(self.keys):
            return self.select(0)
        return self._commit(self.preedit)

    def toggle(self):
        text=self._commit(self.preedit) if self.keys else ''
        self.ascii=not self.ascii
        self.reset(True)
        return text

    def handle(self, key, *, release=False, ctrl=False, alt=False, shift=False, caps=False):
        """Return handled flag and commit text. One key never commits twice."""
        if self.private:
            return False,''
        if key in ('Shift_L','Shift_R'):
            if not release:
                self.shift=None if (ctrl or alt) else key
                return False,''
            toggle=self.shift==key
            self.shift=None
            if toggle: return True,self.toggle()
            return False,''
        if release:
            return False,''
        self.shift=None
        if key in MODIFIERS: return False,''
        if ctrl and not alt and not shift and key=='Delete' and self.items:
            current=self.items[self.selected]
            if current.kind==5:
                self.store.forget(self.keys[:current.used],current.text)
                self.refresh()
            return True,''
        if ctrl or alt:
            if self.keys:
                self.reset(True)
            return False,''
        if self.ascii or caps:
            return False,''
        if key=='Escape' and self.keys:
            self.reset()
            return True,''
        if key=='BackSpace':
            if not self.keys:
                self.context=self.context[:-1]
                return False,''
            if self.parts and (self.undo_ready or not self.cursor or len(self.keys)==1):
                code,_,_=self.parts.pop()
                self.keys=code+self.keys
                self.cursor=len(code)
                self.undo_ready=bool(self.parts)
            elif self.cursor:
                i=self.cursor
                self.keys=self.keys[:i-1]+self.keys[i:]
                self.cursor-=1
            self.refresh()
            return True,''
        if self.keys and key in ('Left','Right','Home','End','Delete'):
            self.undo_ready=False
            if key=='Home': self.cursor=0
            elif key=='End': self.cursor=len(self.keys)
            elif key=='Left': self.cursor=max(0,self.cursor-1)
            elif key=='Right': self.cursor=min(len(self.keys),self.cursor+1)
            elif self.cursor<len(self.keys):
                self.keys=self.keys[:self.cursor]+self.keys[self.cursor+1:]
                if not self.keys and self.parts:
                    code,_,_=self.parts.pop()
                    self.keys=code
                    self.cursor=len(code)
            self.refresh()
            return True,''
        if self.keys and key in ('Up','Down','Page_Up','Page_Down'):
            if key in ('Up','Down'):
                self.move(1 if key=='Down' else -1)
            else:
                self.page_by(-1 if key=='Page_Up' else 1)
            return True,''
        if self.keys and self.items:
            previous,next_page=PAGE_KEYS[self.paging]
            if key in previous or key in next_page:
                self.page_by(-1 if key in previous else 1)
                return True,''
        if self.keys and key in ('Return','KP_Enter'):
            return True,self._commit(self.preedit)
        if self.keys and key=='Tab':
            if self.hint:
                return True,self._commit(self.fixed+self.hint)
            self.move(1)
            return True,''
        if self.keys and key in ('space',' '):
            if not self.items: return True,self._commit(self.preedit)
            return True,self.select()
        if self.keys and len(key)==1 and '1'<=key<='9':
            digit=int(key)
            if digit<=self.page_size:
                return True,self.select(self.page*self.page_size+digit-1)
            return True,''
        semicolon=(key==';' and self.cursor%2 and
                   self.store.native.normalized(self.keys[self.cursor-1]+';') is not None)
        if (len(key)==1 and 'a'<=key<='z') or semicolon:
            if len(self.keys)+sum(len(k) for k,_,_ in self.parts)>=128:
                return True,''
            i=self.cursor
            self.keys=self.keys[:i]+key+self.keys[i:]
            self.cursor+=1
            self.undo_ready=False
            self.refresh()
            return True,''
        if self.punctuation and (key in PUNCT or key in self.quotes):
            if self.numeric and not self.keys and key=='.':
                self.numeric=False
                return False,''
            prefix=self.finish()
            if key in self.quotes:
                chars='“”' if key=='"' else '‘’'
                punct=chars[int(self.quotes[key])]
                self.quotes[key]=not self.quotes[key]
            else:
                punct=PUNCT[key]
            self.context=''
            self.numeric=False
            return True,prefix+punct
        if self.keys and len(key)==1:
            return True,self._commit(self.preedit+key)
        if not self.keys:
            self.context=''
            self.numeric=bool(len(key)==1 and '0'<=key<='9')
        return False,''
