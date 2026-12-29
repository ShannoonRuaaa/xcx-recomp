"""Scripts that start and stop while the game runs (runtime/mod_runtime.c, mod_runtime_switch): the driver changes
enabled.txt step by step (MOD_TEST_SWITCH) while the other mods run on."""
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
EXE=Path(os.environ.get('MOD_TEST_EXE',str(ROOT/'build/mod-test')))
LOADED,DISABLED,INCOMPATIBLE,FAULTED=1,2,3,4

def script(id,init='',events='',top=''):
    return (f"local n=0\n{top}\nreturn {{init=function() n=n+1; host.log('{id} init '..n) {init} end,\n"
            f" shutdown=function() host.log('{id} shutdown '..n) end, events={{\n"
            f" ['host.started']=function() n=n+1; host.log('{id} started '..n) end,\n"
            f" ['game.save.loaded']=function() n=n+1; host.log('{id} loaded '..n) end{',' if events else ''}\n {events}}}}}\n")

class Switch(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)/'mods'; self.root.mkdir()
    def mod(self,id,text=None,ini=False,**more):
        d=self.root/id; d.mkdir()
        if ini: (d/'mod.ini').write_text(f'id={id}\napi=2\nlanguage=lua55-basic-v1\nversion=0.1.0\n'+''.join(f'{k}={v}\n' for k,v in more.items()),encoding='utf-8')
        else: (d/'mod.json').write_text(json.dumps({'id':id,'version':'1.0.0','script':'main.lua',**more}),encoding='utf-8')
        (d/'main.lua').write_text(text or script(id),encoding='utf-8')
    def run_host(self,first,steps,**env):
        (self.root/'enabled.txt').write_text('\n'.join(first.split())+'\n',encoding='utf-8')
        p=subprocess.run([str(EXE),str(self.root)],capture_output=True,text=True,timeout=60,env={**os.environ,'MOD_TEST_SWITCH':steps,**env})
        self.assertEqual((p.returncode,p.stderr),(0,''),p.stdout[-3000:])
        self.assertNotIn('accounting violation',p.stdout)
        for line in p.stdout.splitlines():
            if ' closed ' in line: self.assertIn('bytes=0 callbacks=0',line)
        parts=re.split(r'^step \d+: .*\n',p.stdout,flags=re.M)
        return parts
    def view(self,out,id):
        m=re.findall(rf'^view: {re.escape(id)} status (\d) start (\d) page (\S*) fields (\d+): (.*)$',out,re.M)
        self.assertEqual(len(m),1,out); return int(m[0][0]),int(m[0][1]),m[0][2],int(m[0][3]),m[0][4]

    def test_on_and_off_with_another_untouched(self):
        self.mod('a'); self.mod('b')
        _,on,off,again=self.run_host('a','a b;a;a b',MOD_TEST_LOADED='1')
        # its own start, then the load it missed, and nothing for the mod that runs already
        self.assertLess(on.index('b init 1'),on.index('b started 2')); self.assertLess(on.index('b started 2'),on.index('b loaded 3'))
        self.assertIn('mods: b started in play',on); self.assertNotIn(' a ',on.split('view:')[0].replace('a b',''))
        self.assertEqual(self.view(on,'b')[:2],(LOADED,0))
        self.assertIn('b shutdown 3',off)
        self.assertEqual(self.view(off,'b')[0],DISABLED); self.assertEqual(self.view(off,'a')[0],LOADED)
        self.assertIn('b init 1',again); self.assertIn('b loaded 3',again)   # a new state, not the old one
        self.assertIn('a shutdown 2',again)   # one start in all, and no load
    def test_no_save_loaded_without_a_save(self):
        self.mod('a'); out=self.run_host('','a')[1]
        self.assertIn('a started 2',out); self.assertNotIn('a loaded',out)
    def test_from_no_mod_at_all_and_back(self):
        self.mod('a'); _,on,off=self.run_host('','a;')
        self.assertEqual(self.view(on,'a')[0],LOADED); self.assertEqual(self.view(off,'a')[0],DISABLED)
    def test_a_stopped_mod_hears_nothing(self):
        self.mod('a',script('a',events="['game.enemy.defeated']=function(e) host.log('a row '..e.row) end"))
        _,off=self.run_host('a','',MOD_TEST_GAME='fault')
        self.assertNotIn('a row',off)
        _,on=self.run_host('','a',MOD_TEST_GAME='fault')
        self.assertIn('a row',on)
    def test_a_stopped_mod_answers_nothing(self):
        self.mod('a',script('a',init="host.answer.set('chest-bonus',3)")); self.mod('b')
        _,off,on=self.run_host('a b','b;a b')
        self.assertIn('game: a answers no more',off); self.assertNotIn('game: b answers no more',off)
        self.assertIn('game: a answers chest-bonus = 3',on)   # the new state's own, not the one before
    def test_a_stopped_mods_feats_leave(self):
        self.mod('a',script('a',init="host.feats.register{title='T', records={{id='x', name='X', desc='D', goals={1,2,3,4}}}}")); self.mod('b')
        _,off,on=self.run_host('a b','b;a b')
        self.assertIn('game: a feats dropped',off); self.assertNotIn('game: b feats dropped',off)
        self.assertIn('game: a feat x ',on); self.assertEqual(self.view(on,'a')[0],LOADED)   # declared again, not refused as a second time
    def test_many_times_over(self):
        self.mod('a',script('a',top="local t={} for i=1,500 do t[i]='x'..i end")); self.mod('b')
        out=self.run_host('b','*300 a b')[1]
        self.assertEqual(out.count('mods: a started in play'),300); self.assertEqual(out.count('mods: b started in play'),300)
        self.assertEqual(self.view(out,'a')[0],LOADED)
        self.assertEqual(len(set(re.findall(r'a closed bytes=0 callbacks=0 peak=(\d+)',out))),1)   # the same each time
    def test_an_update_starts_it_again(self):
        self.mod('a'); self.mod('b'); (self.root/'step-2-a').write_text(script('a').replace("a init","a new init"),encoding='utf-8')
        _,same,new=self.run_host('a b','a b;a b')
        self.assertNotIn(' in play',same); self.assertIn('mods: a stopped in play',new); self.assertIn('a new init 1',new); self.assertNotIn('mods: b st',new)
    def test_an_update_with_a_part_for_the_start(self):
        for id in 'ab': self.mod(id)
        for id in 'ab': (self.root/id/'romfs-2').write_text('')   # a with the script it had, b with a new one
        (self.root/'step-2-b').write_text(script('b').replace('b init','b new init'),encoding='utf-8')
        _,same,new=self.run_host('a b','a b;a b')
        self.assertNotIn(' in play',same)
        for id in 'ab':
            self.assertIn(f'mods: {id} stopped in play',new); self.assertNotIn('init',new.split('view:')[0])
            self.assertEqual(self.view(new,id)[:2],(DISABLED,1))
    def test_a_row_of_a_mod_that_is_off_again(self):
        self.mod('broken'); (self.root/'broken'/'main.lua').unlink()
        _,on,off=self.run_host('','broken;')
        self.assertEqual(self.view(on,'broken')[0],INCOMPATIBLE); self.assertEqual(self.view(off,'broken'),(DISABLED,0,'',0,''))
    def test_a_failed_init_says_why_and_the_rest_run(self):
        self.mod('a',script('a',init="; error('no good')")); self.mod('b')
        _,out,again=self.run_host('b','a b;a b')
        v=self.view(out,'a'); self.assertEqual(v[0],FAULTED); self.assertIn('no good',v[4]); self.assertEqual(self.view(out,'b')[0],LOADED)
        self.assertNotIn('a init',again)   # not tried over and over
    def test_a_broken_package_says_why(self):
        self.mod('a'); (self.root/'a'/'main.lua').unlink()
        v=self.view(self.run_host('','a')[1],'a'); self.assertEqual(v[0],INCOMPATIBLE); self.assertIn('missing',v[4])
    def test_mod_ini_waits_for_the_start(self):
        self.mod('old',ini=True); self.mod('stays',ini=True)
        out=self.run_host('stays','old')[1]
        self.assertNotIn('init',out.split('view:')[0]); self.assertNotIn(' in play',out)
        self.assertEqual(self.view(out,'old')[:2],(DISABLED,1)); self.assertEqual(self.view(out,'stays')[:2],(LOADED,1))
    def test_a_menu_entry_waits_for_the_start(self):
        page=("; host.settings.register({version=1,id='p',title='P',fields={{id='x',label='X',type='bool',default=true}}})"
              "; local ok,why=host.menu.register({version=1,location='online',id='e',page='p',label='E'}); host.log('menu '..tostring(ok)..' '..tostring(why))")
        self.mod('m',script('m',init=page))
        start,off=self.run_host('m','')
        if 'menu true' in start:   # accepted at the start: it runs until the next one
            self.assertNotIn('shutdown',off.split('view:')[0]); self.assertEqual(self.view(off,'m')[:2],(LOADED,1))
        _,late,again=self.run_host('','m;m')
        self.assertIn('menu nil unavailable',late); self.assertNotIn('mods: m started in play',late); self.assertNotIn('m started',late)
        self.assertEqual(self.view(late,'m'),(DISABLED,1,'',0,'The script starts with the game: turned on, it runs from the next start.')); self.assertNotIn('m init',again)
    def test_settings_go_and_come_back(self):
        self.mod('s',script('s',init="; host.settings.register({version=1,id='p',title='P',fields={{id='x',label='X',type='bool',default=true}}})"))
        _,on,off,again=self.run_host('','s;;s')
        self.assertEqual(self.view(on,'s')[2:4],('p',1)); self.assertEqual(self.view(off,'s')[2:4],('',0)); self.assertEqual(self.view(again,'s')[2:4],('p',1))
    def test_needed_by_another(self):
        self.mod('base'); self.mod('top',ini=True,requires='base')
        out=self.run_host('base top','top')[1]   # top could not start again, so what it needs runs on until the next start
        self.assertNotIn('stopped in play',out)
        self.assertEqual(self.view(out,'top')[0],LOADED); self.assertEqual(self.view(out,'base')[:2],(LOADED,1))
    def test_one_that_waits_for_the_start_needs_it(self):
        self.mod('base'); self.mod('top',ini=True,requires='base')
        (self.root/'step-3-base').write_text(script('base').replace('base init','base new init'),encoding='utf-8')
        _,on,both,new,off=self.run_host('','base;base top;base top;top')   # top does not run, so base is free to
        self.assertIn('mods: base started in play',on); self.assertNotIn(' in play',both)
        self.assertIn('mods: base stopped in play',new); self.assertIn('base new init',new); self.assertEqual(self.view(new,'base')[:2],(LOADED,0))
        self.assertIn('mods: base stopped in play',off); self.assertNotEqual(self.view(off,'top')[0],LOADED)
    @unittest.skipUnless(os.environ.get('MOD_SWITCH_EXE'),'tests/mods/check.py builds it')
    def test_the_real_thread(self):
        for id in 'abcde': self.mod(id)
        p=subprocess.run([os.environ['MOD_SWITCH_EXE'],str(self.root)],capture_output=True,text=True,timeout=60)
        self.assertEqual((p.returncode,p.stdout.splitlines()[-1:]),(0,['switches ok']),p.stdout+p.stderr)
    @unittest.skipUnless(os.environ.get('MOD_SWITCH_EXE'),'tests/mods/check.py builds it')
    def test_a_late_library_of_a_mod_another_needs(self):
        for n in ('0','1'):   # the driver's: still being made at the start, or refused and then replaced
            with self.subTest(n):
                self.root=Path(self.temp.name)/('mods'+n); self.root.mkdir()
                self.mod('base',script='main.wasm',requires=['wasm-mods']); (self.root/'base'/'main.wasm').write_bytes(b'x')
                self.mod('top',ini=True,requires='base'); (self.root/'enabled.txt').write_text('base\ntop\n')
                p=subprocess.run([os.environ['MOD_SWITCH_EXE'],str(self.root),'needed'],capture_output=True,text=True,timeout=60)
                self.assertEqual((p.returncode,p.stdout.splitlines()[-1:]),(0,['switches ok']),p.stdout+p.stderr)
    def test_waits_for_its_rules_but_not_for_ever(self):
        self.mod('slow'); out=self.run_host('','slow',MOD_TEST_WAIT='1')[1]
        self.assertLess(out.index('1 waiting'),out.index('slow init')); self.assertEqual(self.view(out,'slow')[0],LOADED)
    def test_the_limit_and_places_used_again(self):
        ids=[f'm{i:02d}' for i in range(130)]
        for i in ids: self.mod(i)
        _,full,other=self.run_host(' '.join(ids[:64]),' '.join(ids[:65])+';'+' '.join(ids[65:129]))
        self.assertNotIn(' in play',full); self.assertIn('m64',full.split('view:')[0])
        self.assertEqual(other.count(' stopped in play'),64); self.assertEqual(other.count(' started in play'),64)
        self.assertEqual(self.view(other,'m128')[0],LOADED)

if __name__=='__main__': unittest.main()
