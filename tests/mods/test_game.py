"""api=2 packages: game events (game.<event> handlers), host.action.* and host.flag, and a package whose mod.json names
its script. The game side is tests/mods/game_stub.c: with MOD_TEST_GAME set it hands over two enemy.defeated and one
zone.entered event and prints the actions it gets."""
import os
import re
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
EXE=Path(os.environ.get('MOD_TEST_EXE',str(ROOT/'build/mod-test')))

COUNTER=("local kills=0\n"
         "return {init=function() end, shutdown=function() end, events={\n"
         " ['host.started']=function() end,\n"
         " ['game.enemy.defeated']=function(e) kills=kills+1; host.log('defeat '..e.name..' row '..e.row..' family '..e.family..' kind '..e.kind)\n"
         "  host.action.toast('kills '..kills)\n"
         "  if kills==2 then host.action.toast('two down'); host.action.give(3,1201,1); host.action.flag('badge',1) end end,\n"
         " ['game.zone.entered']=function(e) host.log('zone '..e.zone..' from '..e.from) end}}\n")

class GameEvents(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)/'mods'; self.root.mkdir()
    def run_host(self,game=True,author=None):
        env=dict(os.environ)
        if author: env['MOD_TEST_AUTHOR']=str(author)
        if game: env['MOD_TEST_GAME']=game if isinstance(game,str) else '1'
        p=subprocess.run([str(EXE),str(self.root)],capture_output=True,text=True,timeout=5,env=env)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr); self.assertEqual(p.stderr,'')
        for line in p.stdout.splitlines():
            if ' closed ' in line: self.assertIn('bytes=0 callbacks=0',line)
        return p.stdout
    def package(self,id,text,api='2'):
        d=self.root/id; d.mkdir()
        (d/'mod.ini').write_text(f'id={id}\napi={api}\nlanguage=lua55-basic-v1\nversion=0.1.0\n',encoding='utf-8')
        (d/'main.lua').write_text(text,encoding='utf-8')
    def enable(self,*ids): (self.root/'enabled.txt').write_text('\n'.join(ids)+'\n',encoding='utf-8')

    def test_events_and_actions(self):
        self.package('hunter',COUNTER); self.enable('hunter')
        out=self.run_host()
        self.assertIn('defeat enemy.defeated row 2021 family 610 kind 610',out)
        self.assertIn('zone 1501 from 0',out)
        self.assertIn('defeat enemy.defeated row 2022 family 610 kind 610',out)
        self.assertLess(out.index('row 2021'),out.index('zone 1501'))   # in the order they happened
        self.assertIn('game: hunter toast kills 1',out)
        self.assertIn('game: hunter toast kills 2',out)
        for s in ['game: hunter toast two down','game: hunter give 3 1201 1','game: hunter flag badge = 1']: self.assertIn(s,out)
        self.assertNotIn(' error',out)

    def heavy(self,id,loops):   # a defeat handler that spends about 2 steps a loop
        self.package(id,"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                        " ['game.enemy.defeated']=function(e) local n=0; for i=1,"+str(loops)+" do n=n+i end end}}\n")
    def light(self,id):
        self.package(id,"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                        " ['game.enemy.defeated']=function(e) host.log('light row '..e.row) end}}\n")
    def test_a_light_mod_is_never_crowded_out(self):
        # the pool is 24000 steps and 1000 per listener, and the mods before one can't take its 1000: aaheavy spends
        # most of the pool, bbheavy is cut short within its share (no fault) and misses the event, and cclight, within
        # its floor, hears every one; the log names the mod that used the most
        self.heavy('aaheavy',9000); self.heavy('bbheavy',9000); self.light('cclight')
        self.enable('aaheavy','bbheavy','cclight')
        out=self.run_host()
        self.assertIn('mods: bbheavy missed a game event (1 so far)',out)
        self.assertIn('most: aaheavy',out)
        self.assertNotIn(' error',out)
        self.assertNotIn('cclight missed',out)
        self.assertIn('cclight log game: light row 2021',out); self.assertIn('cclight log game: light row 2022',out)
    def test_a_mod_past_its_share_faults_and_the_others_still_hear(self):
        # six listeners: 30000 steps, a share of 4900. ccheavy runs out of what bbheavy and the floors kept for the
        # three after it leave, past its share: it faults; the light mods before and after it hear every event
        self.light('aalight'); self.heavy('bbheavy',9000); self.heavy('ccheavy',9000)
        for id in ('ddlight','eelight','fflight'): self.light(id)
        self.enable('aalight','bbheavy','ccheavy','ddlight','eelight','fflight')
        out=self.run_host()
        self.assertIn('ccheavy error game: aggregate dispatch budget exceeded',out)
        self.assertNotIn('bbheavy error',out)
        for id in ('aalight','ddlight','eelight','fflight'):
            self.assertIn(f'{id} log game: light row 2021',out); self.assertIn(f'{id} log game: light row 2022',out)
        self.assertNotIn('missed',out)
    def test_64_mods_each_get_their_floor(self):
        # the most Lua mods that run (MOD_LIMIT): a heavy one first and 63 that use most of their 1000-step floor;
        # every one hears every defeat
        self.heavy('aaheavy',9000)
        ids=['m%02d'%i for i in range(63)]
        for id in ids: self.heavy(id,200)
        self.enable('aaheavy',*ids)
        out=self.run_host('bench:4')
        self.assertNotIn('missed',out); self.assertNotIn(' error',out)
        self.assertEqual(out.count(' ready '),64)
    def test_a_burst_of_events_reaches_every_mod(self):
        # each event has its own shared budget: 24 defeats in a row, three mods using about two thirds of it together
        for id in ('one','two','three'): self.heavy(id,2500)
        self.enable('one','two','three')
        out=self.run_host('bench:24')
        self.assertNotIn('missed',out); self.assertNotIn(' error',out)

    def test_event_seq_time_and_saved_version(self):
        # every event says which one of its kind it is and when (ms); save.loaded says the mod's version in that save
        self.package('stamps',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                              " ['game.save.loaded']=function(e) host.log('loaded seq '..e.seq..' saved '..tostring(e.saved_version)..' own '..tostring(host.has('enemy.defeated.own'))) end,\n"
                              " ['game.enemy.defeated']=function(e) host.log('defeat seq '..e.seq..' time '..e.time) end}}\n")
        self.package('fresh',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                             " ['game.save.loaded']=function(e) host.log('fresh saved '..tostring(e.saved_version)) end}}\n")
        self.enable('stamps','fresh'); out=self.run_host()
        self.assertIn('loaded seq 1 saved 0.0.9 own true',out); self.assertIn('fresh saved nil',out)
        self.assertIn('defeat seq 1 time 200',out); self.assertIn('defeat seq 2 time 300',out)
    def test_a_dropped_event_shows_as_a_gap(self):
        self.package('gaps',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                            " ['game.enemy.defeated']=function(e) host.log('row '..e.row..' seq '..e.seq) end}}\n")
        self.enable('gaps'); out=self.run_host('gap')
        self.assertIn('row 1 seq 1',out); self.assertIn('row 3 seq 3',out)
    def test_answers(self):
        # set in init and again on an event; a question the game doesn't ask is an error, and the fault ends its answers
        self.package('lucky',"return {init=function() host.log('set '..tostring(host.answer.set('chest-bonus',3))..' '..tostring(host.has('host.answer.set'))"
                             "..' '..tostring(host.has('answer.chest-bonus'))..' '..tostring(host.has('answer.weather'))) end, shutdown=function() end,\n"
                             " events={['host.started']=function() end, ['game.enemy.defeated']=function(e) host.answer.set('chest-bonus',e.row) end}}\n")
        self.package('wrong',"return {init=function() host.answer.set('chest-bonus',1) end, shutdown=function() end, events={['host.started']=function() end,\n"
                             " ['game.enemy.defeated']=function(e) host.answer.set('weather',1) end}}\n")
        self.enable('lucky','wrong'); out=self.run_host()
        self.assertIn('set true true true false',out)
        for s in ['game: lucky answers chest-bonus = 3','game: lucky answers chest-bonus = 2021','game: lucky answers chest-bonus = 2022']: self.assertIn(s,out)
        self.assertIn('the game asks no such question',out)
        self.assertNotIn('wrong answers weather',out)
        self.assertLess(out.index('the game asks no such question'),out.index('game: wrong answers no more'))
        self.assertLess(out.index('game: wrong answers no more'),out.index('game: lucky answers chest-bonus = 2022'))
    def test_an_answer_is_a_whole_number_and_a_left_out_mod_has_none(self):
        self.package('half',"return {init=function() host.answer.set('chest-bonus',1.5) end, shutdown=function() end, events={}}\n")
        self.enable('half'); out=self.run_host()
        self.assertIn('half error',out); self.assertNotIn('half answers chest-bonus',out)
    def test_has_and_limits(self):
        self.package('asks',"return {init=function() host.log('has '..tostring(host.has('game.enemy.defeated'))..' '..tostring(host.has('host.action.give'))"
                            "..' '..tostring(host.has('game.dragon.tamed'))..' '..tostring(host.has('host.teleport'))..' '..tostring(host.has('host.value'))"
                            "..' steps '..host.limits.steps_per_call..' mods '..host.limits.mods..' toast '..host.limits.toast_bytes) end,"
                            " shutdown=function() end, events={['host.started']=function() end}}")
        self.enable('asks'); out=self.run_host()
        self.assertIn('has true true false false true steps 20000 mods 64 toast 95',out)
    def test_an_event_from_a_newer_build_is_a_note(self):
        # an api=2 mod listening for an event this build lacks still runs; the Mods tab and the log say what it needs
        self.package('ahead',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                             " ['game.dragon.tamed']=function(e) host.log('tamed') end,\n"
                             " ['game.enemy.defeated']=function(e) host.log('row '..e.row) end}}\n")
        self.enable('ahead'); out=self.run_host()
        self.assertIn('mods: ahead listens for game.dragon.tamed, which needs a newer build',out)
        self.assertIn('ahead log game: row 2021',out); self.assertNotIn('tamed',out.replace('dragon.tamed',''))
        self.package('typo',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                            " ['enemy.defeated']=function(e) end}}\n")
        self.enable('typo'); self.assertIn('unsupported event name',self.run_host())   # outside game. and host.: still an error

    def test_no_events_without_the_game(self):
        self.package('hunter',COUNTER); self.enable('hunter')
        out=self.run_host(game=False)
        self.assertNotIn('defeat',out); self.assertIn('hunter',out)

    def test_api_1_gets_neither_events_nor_actions(self):
        self.package('old',COUNTER,api='1'); self.enable('old')
        out=self.run_host()
        self.assertIn('unsupported event name',out)   # game.* is api=2's
        self.package('old2',"return {init=function() host.log('action is '..type(host.action)..', api '..host.api) end, shutdown=function() end, events={['host.started']=function() end}}",api='1')
        self.enable('old2'); out=self.run_host()
        self.assertIn('action is nil, api 1',out)

    def test_bad_calls_fail_the_package_not_the_host(self):
        self.package('bad',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                           " ['game.enemy.defeated']=function(e) host.action.toast('') end}}")
        self.package('good',COUNTER); self.enable('bad','good')
        out=self.run_host()
        self.assertIn('a toast is 1 to 95 bytes of text',out)
        self.assertIn('game: good toast kills 1',out)   # the other package goes on
        self.package('neg',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                           " ['game.enemy.defeated']=function(e) host.action.give(3,-1,1) end}}")
        self.enable('neg'); out=self.run_host()
        self.assertIn('a whole number from 0 to 4294967295',out)

    def test_a_data_mod_left_out_sleeps(self):
        for id in ('refused','reef'):
            d=self.root/id; d.mkdir()
            (d/'mod.json').write_text('{"script": "main.lua"}',encoding='utf-8'); (d/'main.lua').write_text(COUNTER,encoding='utf-8')
        self.enable('refused','reef'); out=self.run_host()
        self.assertIn('game: reef toast kills 2',out)
        self.assertNotIn('game: refused',out); self.assertNotIn('refused log',out)

    def test_a_mod_stopped_in_a_game_event_is_back_after_a_load(self):
        # the user's rule (2026-12-15): the game's outcome stays vanilla, the Mods tab says why, and the mod is off
        # until the next save load; past the step budget counts the same as an error
        self.package('shaky',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                             " ['game.enemy.defeated']=function(e) host.log('row '..e.row); if e.row==1 then while true do end end end}}")
        self.package('steady',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                              " ['game.enemy.defeated']=function(e) host.log('row '..e.row) end}}")
        self.enable('shaky','steady'); out=self.run_host('fault')
        self.assertIn('shaky error game',out)
        self.assertNotIn('shaky log game: row 2',out)   # off after its fault
        self.assertIn('steady log game: row 2',out)    # the other mod carries on
        self.assertIn('shaky back after a save load',out)
        self.assertIn('shaky log game: row 3',out)
        self.assertLess(out.index('shaky back after a save load'),out.index('shaky log game: row 3'))

    def test_reads_its_own_state(self):
        self.package('reader',"return {init=function() host.log('flag '..tostring(host.flag('badge'))..' '..tostring(host.flag('none'))"
                              "..' value '..tostring(host.value('kills'))..' '..tostring(host.value('none'))) end,"
                              " shutdown=function() end, events={['host.started']=function() end}}")
        self.enable('reader'); out=self.run_host()
        self.assertIn('flag 7 nil value 3 nil',out)

    def test_mod_json_names_the_script(self):
        d=self.root/'reef'; d.mkdir()
        (d/'mod.json').write_text('{"id": "reef", "version": "2", "name": "Reef hunters", "script": "logic.lua",'
                                  ' "flags": [{"name": "badge", "type": 1}]}',encoding='utf-8')
        (d/'logic.lua').write_text(COUNTER,encoding='utf-8'); self.enable('reef')
        out=self.run_host()
        self.assertIn('game: reef toast kills 2',out)
        self.assertIn('2.0.0',out)   # a bare version number reads as N.0.0
        for text,why in [('{"id": "other", "script": "logic.lua"}','id'),('{"script": "../x.lua"}','path'),('{"script": "logic.txt"}','not lua'),
                         ('{"version": "1"}','no script'),('{"script": "logic.lua", "api": 3}','api')]:
            (d/'mod.json').write_text(text,encoding='utf-8')
            out=self.run_host()
            self.assertIn('no mod.ini, and no mod.json naming a .lua or .wasm script',out,why)
            self.assertNotIn('game: reef',out,why)

    FEATS=("return {init=function()\n"
           "  host.feats.register{title='Hunting', records={\n"
           "   {id='hunts', name={en='Hunts', fr='Chasses'}, desc='Enemies defeated.', goals={1,10,25,50}}}}\n"
           " end, shutdown=function() end, events={['host.started']=function() end,\n"
           " ['game.enemy.defeated']=function(e) assert(host.feats.add('hunts',1)); assert(host.feats.raise('hunts',e.row))\n"
           "  assert(not host.feats.add('nothing',1)) end}}\n")
    def test_feats(self):
        self.package('hunter',self.FEATS); self.enable('hunter')
        out=self.run_host()
        self.assertIn('game: hunter feat hunts "Hunts" (fr "Chasses") "Enemies defeated." goals 1 10 25 50 in "Hunting"',out)
        self.assertIn('game: hunter/hunts add 1',out); self.assertIn('game: hunter/hunts raise 2021',out)
        self.assertNotIn(' error',out)

    def refused(self,register,said):
        self.package('wrong',"return {init=function() host.feats.register("+register+") end, shutdown=function() end,"
                             " events={['host.started']=function() end}}\n")
        self.enable('wrong')
        out=self.run_host()
        self.assertIn('wrong error init:',out); self.assertIn(said,out); self.assertNotIn('game: wrong feat',out)
    def test_feats_goals_must_rise(self):
        self.refused("{title='T', records={{id='a', name='A', desc='D', goals={1,2,2,3}}}}",'rising')
    def test_feats_texts_need_english(self):
        self.refused("{title='T', records={{id='a', name={fr='A'}, desc='D', goals={1,2,3,4}}}}",'in English')
    def test_feats_unknown_key(self):
        self.refused("{title='T', records={{id='a', name='A', desc='D', goals={1,2,3,4}, icon=1}}}",'no such key: icon')

    def test_feats_compact(self):
        self.package('slim',self.FEATS.replace("title='Hunting',","title='Hunting', compact=true,")); self.enable('slim')
        self.assertIn('game: slim feats compact 1',self.run_host())
    def test_feats_compact_is_a_boolean(self):
        self.refused("{title='T', compact=1, records={{id='a', name='A', desc='D', goals={1,2,3,4}}}}",'compact is true or false')

    def test_feats_dropped_when_init_fails(self):
        self.package('broken',"return {init=function() host.feats.register{title='T', records={{id='a', name='A', desc='D',"
                              " goals={1,2,3,4}}}}; error('later') end, shutdown=function() end, events={['host.started']=function() end}}\n")
        self.enable('broken')
        self.assertIn('game: broken feats dropped',self.run_host())

    def test_example_feats_mod(self):
        shutil.copytree(ROOT/'examples/mods/feats-example',self.root/'feats-example'); self.enable('feats-example')
        out=self.run_host('travel')
        for feat in ['defeats','warps','streak']: self.assertIn('game: feats-example feat '+feat+' ',out)
        self.assertEqual(out.count('game: feats-example/defeats add 1'),3)
        self.assertEqual(out.count('game: feats-example/warps add 1'),1)
        self.assertEqual([l.rsplit(' ',1)[1] for l in out.splitlines() if l.startswith('game: feats-example/streak raise')],['1','2','1'])
        self.assertNotIn(' error',out)

    def test_coop_key(self):
        # "shared" (the default), "local" or "never"; anything else rejects the package, in mod.json and mod.ini alike
        d=self.root/'reef'; d.mkdir(); (d/'logic.lua').write_text(COUNTER,encoding='utf-8'); self.enable('reef')
        for coop,ok in [('"local"',True),('"shared"',True),('"never"',True),('"both"',False),('1',False)]:
            (d/'mod.json').write_text('{"script": "logic.lua", "coop": '+coop+'}',encoding='utf-8')
            out=self.run_host()
            self.assertEqual('game: reef toast kills 2' in out,ok,coop)
        self.package('inifile',COUNTER); ini=self.root/'inifile'/'mod.ini'
        ini.write_text(ini.read_text(encoding='utf-8')+'coop=local\n',encoding='utf-8'); self.enable('inifile')
        self.assertIn('game: inifile toast kills 2',self.run_host())
        ini.write_text(ini.read_text(encoding='utf-8').replace('coop=local','coop=never'),encoding='utf-8')
        self.assertIn('game: inifile toast kills 2',self.run_host())
        ini.write_text(ini.read_text(encoding='utf-8').replace('coop=never','coop=yes'),encoding='utf-8')
        self.assertIn('Invalid coop',self.run_host())

    # Author mode (docs/lua-mods.md, "Author mode"): what the rules leave open, done on purpose.
    def logger(self,id,extra=''):
        self.package(id,"return {init=function() host.log('init') "+extra+" end, shutdown=function() end, events={['host.started']=function() host.log('started') end,\n"
                        " ['game.save.loaded']=function(e) host.log('loaded') end,\n"
                        " ['game.enemy.defeated']=function(e) host.log('row '..e.row..' seq '..e.seq) end}}\n")
    def test_author_mode_shuffles_between_mods_and_holds_events_in_order(self):
        ids=['m1','m2','m3','m4']
        for id in ids: self.logger(id)
        self.enable(*ids)
        orders=set()
        for seed in (1,2,3,4,5):
            out=self.run_host(author=seed)
            self.assertIn('author mode on (seed %d)'%seed,out)
            for id in ids:   # each mod hears its own events in order
                self.assertLess(out.index(id+' log game: row 2021'),out.index(id+' log game: row 2022'))
            orders.add(tuple(sorted(ids,key=lambda i:out.index(i+' log game: row 2021'))))
            self.assertRegex(out,r'author mode: [1-9]\d* events shuffled between mods, [1-9]\d* held back')
        self.assertGreater(len(orders),1)   # the order between mods differs from seed to seed
        self.assertNotIn('author mode',self.run_host())   # off unless asked for

    def test_author_mode_starts_each_script_again_at_a_save_load(self):
        # rows 1 and 2, a save load, row 3: a count kept in a Lua variable starts over, and what init registered the
        # first time (a settings page here) stands without a second declaration or an error
        self.package('counter',"local kills=0\nreturn {init=function() host.log('init'); host.settings.register{version=1,id='page',title='T',fields={{id='on',label='On',type='bool',default=false}}} end,"
                               " shutdown=function() end, events={['host.started']=function() host.log('started') end,"
                               " ['game.save.loaded']=function(e) host.log('loaded') end,"
                               " ['game.enemy.defeated']=function(e) kills=kills+1; host.log('row '..e.row..' kills '..kills) end}}")
        self.enable('counter')
        out=self.run_host('fault',author=7)
        self.assertIn('counter log game: row 2 kills 2',out)
        self.assertIn('counter started again at the save load (author mode)',out)
        self.assertIn('counter log game: row 3 kills 1',out)
        self.assertEqual(out.count('counter log init: init'),2); self.assertEqual(out.count('counter log event: started'),1)   # host.started once
        self.assertNotIn(' error',out)
        self.assertLess(out.index('started again'),out.index('counter log game: loaded'))
        self.assertIn('counter log game: row 3 kills 3',self.run_host('fault'))   # without it the state lives on

    def test_author_mode_gives_only_the_floor(self):
        # big needs about 1200 steps: past its own floor, within it plus what a light mod ahead of it leaves; it
        # faults wherever the shuffle puts it, so steps one mod leaves never pass to the next
        self.heavy('big',600)
        self.package('small',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,\n"
                             " ['game.enemy.defeated']=function(e) host.log('small row '..e.row) end}}\n")
        self.package('limits',"return {init=function() host.log('per event '..host.limits.steps_per_event..' floor '..host.limits.steps_floor) end,"
                              " shutdown=function() end, events={['host.started']=function() end}}")
        self.enable('big','small','limits')
        orders=set()
        for seed in range(1,17):
            out=self.run_host(author=seed)
            self.assertIn('big error game',out,seed); self.assertNotIn('small error',out,seed)
            self.assertIn('small row',out,seed); orders.add(out.index('small row')<out.index('big error game'))   # big faults at the first row, then hears no more
        self.assertEqual(orders,{True,False})   # small ran ahead of big at least once: its leftover steps didn't help
        self.assertIn('per event 1000 floor 1000',out)
        out=self.run_host()
        self.assertNotIn('big error',out); self.assertIn('per event 25000 floor 1000',out)

    def test_author_mode_skips_seq_numbers(self):
        # host.log keeps only a mod's first lines, so the mod checks the order itself and says so at shutdown
        self.package('gaps',"local n,last,ordered=0,0,true\nreturn {init=function() end, events={['host.started']=function() end,\n"
                            " ['game.enemy.defeated']=function(e) n=n+1; if e.seq<=last then ordered=false end; last=e.seq end},\n"
                            " shutdown=function() host.log('heard '..n..' last seq '..last..' ordered '..tostring(ordered)) end}\n")
        self.enable('gaps')
        out=self.run_host('bench:40',author=9)
        m=re.search(r'heard (\d+) last seq (\d+) ordered (\w+)',out); self.assertTrue(m,out)
        self.assertEqual(m.group(1),'40'); self.assertEqual(m.group(3),'true')   # every event, in order
        self.assertGreater(int(m.group(2)),40)   # with numbers skipped
        self.assertRegex(out,r'[1-9]\d* seq numbers skipped')
        self.assertIn('heard 40 last seq 40 ordered true',self.run_host('bench:40'))

if __name__=='__main__': unittest.main()
