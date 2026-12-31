from pathlib import Path
import hashlib
import os
import re
import shutil
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
EXE=Path(os.environ.get('MOD_SETTINGS_EXE',str(ROOT/'build/mod-settings-test')))

class Settings(unittest.TestCase):
 def setUp(self):
  self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup);self.base=Path(self.temp.name);self.packages=self.base/'mods';shutil.copytree(ROOT/'tests/mods/ui-packages',self.packages);self.settings=self.base/'mod-settings';self.settings.mkdir()
 def run_host(self,*args,fail=False):
  env=os.environ.copy();env.pop('MOD_SAVE_FAIL',None)
  if fail:env['MOD_SAVE_FAIL']='1'
  p=subprocess.run([str(EXE),str(self.packages),str(self.settings),*args],capture_output=True,text=True,env=env,timeout=5)
  self.assertEqual(p.returncode,0,p.stdout+p.stderr);self.assertEqual(p.stderr,'');return p.stdout
 def values(self,out):return {(m,f):int(v) for m,f,t,v in re.findall(r'^field (\S+) (\S+) (\d+) (-?\d+)$',out,re.M)}
 def test_two_pages_changes_and_restart(self):
  out=self.run_host('--set=alpha:strength:41','--set=beta:size:7','--set=alpha:theme:1')
  self.assertIn('alpha changed strength 41',out);self.assertIn('beta changed size 7',out);self.assertIn('alpha changed theme bright',out)
  values=self.values(self.run_host());self.assertEqual(values['alpha','strength'],41);self.assertEqual(values['beta','size'],7);self.assertEqual(values['alpha','theme'],1)
 def test_status_and_disabled_never_runs(self):
  out=self.run_host();self.assertIn('view alpha 1 3',out);self.assertIn('view beta 1 3',out);self.assertIn('view disabled 2 0',out);self.assertIn('view incompatible 3 0',out);self.assertNotIn('must never execute',out)
 def test_stale_cancel_and_shutdown(self):
  for args in [('--stale=alpha:strength:99',),('--queue=alpha:strength:99','--close','--drain'),('--queue=alpha:strength:99','--shutdown','--drain')]:
   out=self.run_host(*args);self.assertEqual(self.values(out)['alpha','strength'],25)
  out=self.run_host('--shutdown','--set=alpha:strength:88');self.assertIn('submitted alpha strength 0',out)
 def test_coalescing(self):
  out=self.run_host('--queue=alpha:strength:20','--queue=alpha:strength:21','--queue=alpha:strength:22','--drain')
  self.assertEqual(self.values(out)['alpha','strength'],22);self.assertNotIn('alpha changed strength 20',out);self.assertIn('alpha changed strength 22',out)
 def test_invalid_stored_and_safe_failure(self):
  p=self.settings/'alpha.ini'
  for content in ['version=1\nhints=b:0\nstrength=i:500\n','version=1\nhints=b:0\nstrength=b:1\n','version=1\nstrength=i:7\nhints=b:0\nstrength=i:8\n','version=1\nhints=b:0\nstrength=\n']:
   p.write_text(content);out=self.run_host();self.assertEqual(self.values(out)['alpha','strength'],25);self.assertEqual(self.values(out)['alpha','hints'],0);self.assertIn('no longer fit: 1',out)
  p.write_text('version=2\n');out=self.run_host();self.assertEqual(self.values(out)['alpha','strength'],25);self.assertIn('Stored settings rejected',out)
  p.write_text('version=1\nstrength=i:40\n');before=p.read_bytes();out=self.run_host('--set=alpha:strength:41',fail=True)
  self.assertEqual(p.read_bytes(),before);self.assertIn('Save failed',out);self.assertEqual(self.values(out)['alpha','strength'],41)
 def test_copy_before_the_first_save_that_loses_something(self):
  p=self.settings/'alpha.ini';old='version=1\nhints=b:0\nstrength=i:500\nolder=i:8\n';p.write_text(old)
  self.run_host('--set=alpha:theme:1');self.assertEqual((self.settings/'alpha.ini.bak').read_text(),old)
  text=p.read_text();self.assertIn('hints=b:0\n',text);self.assertIn('strength=i:25\n',text);self.assertIn('older=i:8\n',text)
  p.write_text('version=1\nstrength=i:900\n');self.run_host('--set=alpha:theme:1');self.assertEqual((self.settings/'alpha.ini.bak').read_text(),old)
  self.assertEqual((self.settings/'alpha.ini.bak2').read_text(),'version=1\nstrength=i:900\n')
 def test_the_log_says_what_is_back_at_its_default_in_english(self):
  (self.settings/'alpha.ini').write_text('version=1\nstrength=i:500\n');out=self.run_env({'MOD_NOTES_OTHER':'1'})
  self.assertIn('\nmods: alpha: Stored values that no longer fit: 1, back at the default. The others are kept.\n','\n'+out);self.assertIn('save alpha other 1',out)
  self.assertNotIn('mods: beta: Stored',out)
 def test_a_registered_page_has_the_old_names_of_mod_json(self):
  (self.settings/'alpha.ini').write_text('version=1\npower=i:41\ntheme=e:light\n')
  (self.packages/'alpha/mod.json').write_text('{"id":"alpha","was":{"settings":{"strength":["power"],"theme.bright":["light"]}}}')
  out=self.run_host();self.assertEqual(self.values(out)['alpha','strength'],41);self.assertEqual(self.values(out)['alpha','theme'],1);self.assertNotIn('no longer fit',out)
 def test_removed_fields_defaults_enum_reorder(self):
  (self.settings/'alpha.ini').write_text('version=1\nremoved=i:8\nstrength=i:40\ntheme=e:bright\n')
  p=self.packages/'alpha/main.lua';s=p.read_text().replace('default=25','default=30').replace("{{id='calm',label='Calm'},{id='bright',label='Bright'}}","{{id='bright',label='Bright'},{id='calm',label='Calm'}}")
  p.write_text(s);out=self.run_host();self.assertEqual(self.values(out)['alpha','strength'],40);self.assertEqual(self.values(out)['alpha','theme'],0)
 def test_invalid_schema_and_field_ids(self):
  p=self.packages/'alpha/main.lua';original=p.read_text()
  cases=[original.replace("id='strength'","id='hints'"),original.replace("label='Show hints'","label='"+'x'*97+"'"),original.replace('version=1','version=3'),original.replace('min=0,max=100','min=100,max=0'),original.replace("type='bool'","type='widget'"),original.replace("id='bright'","id='calm'")]
  for source in cases:
   p.write_text(source);out=self.run_host();self.assertIn('view alpha 4 0',out);self.assertIn('view beta 1 3',out)
 def test_fault_while_open(self):
  p=self.packages/'alpha/main.lua';p.write_text(p.read_text().replace("host.log('alpha changed '","error('faulted handler');host.log('alpha changed '"))
  out=self.run_host('--set=alpha:strength:41','--set=alpha:strength:42');self.assertIn('view alpha 4 3',out);self.assertIn('submitted alpha strength 0',out);self.assertEqual(self.values(out)['alpha','strength'],41)
 def test_package_update_preserves_settings_without_rebuild(self):
  self.run_host('--set=beta:size:8');saved=(self.settings/'beta.ini').read_bytes();before=hashlib.sha256(EXE.read_bytes()).hexdigest()
  p=self.packages/'beta/main.lua';p.write_text(p.read_text().replace('beta ready','updated beta ready'))
  out=self.run_host();self.assertIn('updated beta ready',out);self.assertEqual(self.values(out)['beta','size'],8);self.assertEqual((self.settings/'beta.ini').read_bytes(),saved);self.assertEqual(hashlib.sha256(EXE.read_bytes()).hexdigest(),before)
 def test_queue_pressure(self):
  ids=[];commands=[]
  for m in range(5):
   id=f'queue{m}';ids.append(id);d=self.packages/id;d.mkdir();(d/'mod.ini').write_text(f'id={id}\nversion=0.1.0\napi=1\nlanguage=lua55-basic-v1\n')
   fields=','.join("{id='f%d',label='Field',type='bool',default=false}"%i for i in range(8))
   (d/'main.lua').write_text("return {init=function() host.settings.register{version=1,id='page',title='Queue',fields={"+fields+"}} end,events={['host.started']=function()end},shutdown=function()end}")
   commands+=['--queue=%s:f%d:1'%(id,i) for i in range(8)]
  (self.packages/'enabled.txt').write_text('\n'.join(ids));out=self.run_host(*commands,'--drain');self.assertEqual(out.count('submitted queue4'),8);self.assertIn('submitted queue4 f0 0',out)
  # the host's own (a setup that is applied): room for every field, with no settings page open and the menu closing
  out=self.run_host('--close',*[c.replace('--queue=','--hosts=') for c in commands],'--dump','--drain')
  self.assertNotRegex(out,r'submitted \S+ \S+ 0');waiting,done=out.split('snapshot pending=40')
  for m in ids:self.assertIn(f'dirty {m} 1',done.split('snapshot pending=0')[0]);self.assertIn(f'dirty {m} 0',done.split('snapshot pending=0')[1])
  self.assertEqual({v for (m,f),v in self.values(done).items() if m in ids},{1});out=self.run_host();self.assertEqual({v for (m,f),v in self.values(out).items() if m in ids},{1})
 def test_host_change_outlives_the_menu(self):
  out=self.run_host('--hosts=alpha:strength:41','--queue=beta:size:7','--close','--drain');values=self.values(out);self.assertEqual((values['alpha','strength'],values['beta','size']),(41,self.values(self.run_host())['beta','size']))
  self.assertIn('alpha changed strength 41',out);self.assertEqual(self.values(self.run_host())['alpha','strength'],41)

 # ---- page version 2 (runtime/mod_page.c, the validator mod.json pages use too)
 V2="""{version=2,id='opts',title='Options',description='A page.',x_note=nil,
  sections={{id='main',title='Main',description='The main part.',fields={
   {id='mode',label='Mode',type='enum',default='calm',description='How it runs.',
    options={{id='calm',label='Calm',description='Quiet.'},{id='loud',label='Loud'}}},
   {id='later',label='Later',type='bool',default=false,applies='next-start',shown_when='mode=loud'}}},
   {id='more',title='More',fields={{id='size',label='Size',type='integer',min=1,max=9,default=4,['x-why']='a note'}}}},
  text={fr={mode='Mode (é)',['mode.calm']='Calme'},['zh-Hans']={mode='Mode (zh)'}}}"""
 def lua_mod(self,id,init,changed="host.log('v2 changed '..e.field..' '..tostring(e.value)..' later='..tostring(host.settings.get('later')))"):
  d=self.packages/id;d.mkdir();(d/'mod.ini').write_text(f'id={id}\nversion=0.1.0\napi=1\nlanguage=lua55-basic-v1\n')
  (d/'main.lua').write_text("return {init=function() "+init+" end,events={['host.started']=function()end,['settings.changed']=function(e) "+changed+" end},shutdown=function()end}")
  e=self.packages/'enabled.txt';e.write_text(e.read_text().rstrip('\n')+'\n'+id+'\n')
 def run_env(self,env,*args):
  e=os.environ.copy();e.pop('MOD_SAVE_FAIL',None);e.update(env)
  p=subprocess.run([str(EXE),str(self.packages),str(self.settings),*args],capture_output=True,text=True,env=e,timeout=5)
  self.assertEqual(p.returncode,0,p.stdout+p.stderr);return p.stdout
 def test_version_2_page(self):
  self.lua_mod('v2',"host.settings.register"+self.V2+" host.log('v2 later '..tostring(host.settings.get('later')))")
  out=self.run_host('--set=v2:later:1','--set=v2:mode:1','--set=v2:size:7')
  self.assertIn('view v2 1 3',out);self.assertIn('page v2 2 sections 2',out)
  self.assertIn('v2 v2 mode section 1 next 0 start 0 shown 0 0',out);self.assertIn('v2 v2 later section 1 next 1 start 0 shown 1 1',out)
  self.assertIn('v2 v2 size section 2 next 0 start 4 shown 0 0',out);self.assertIn('text v2 fr Mode (é)',out)
  # a next-start field is saved but sends no settings.changed, and get keeps the value it had at this start
  self.assertNotIn('v2 changed later',out);self.assertIn('v2 changed mode loud later=false',out);self.assertIn('v2 changed size 7 later=false',out)
  self.assertEqual((self.settings/'v2.ini').read_text(),'version=1\nmode=e:loud\nlater=b:1\nsize=i:7\n')
  out=self.run_host();self.assertIn('v2 later true',out);self.assertEqual(self.values(out)['v2','size'],7)
  self.assertIn('view alpha 1 3',out)   # version 1 pages beside it as before
 def test_version_2_refusals(self):
  cases=[(self.V2.replace("title='Options',","title='Options',colour='red',"),'unknown key "colour"'),
         (self.V2.replace("shown_when='mode=loud'","shown_when='size=4'"),'names no field before this one'),
         (self.V2.replace("version=2","version=3"),'page version 3 needs a newer build'),
         (self.V2.replace("{id='size',","x=1,{id='size',"),'mixes a list with named keys'),
         (self.V2.replace("default=4,","default=function() end,"),'tables, strings, numbers and booleans only'),
         (self.V2.replace("fr={mode='Mode (é)',","fr={nope='x',mode='Mode (é)',"),'text.fr.nope: no such text'),
         (self.V2.replace("text={","actions={{id='go',label='Go'}},text={"),'missing ui.action handler')]
  for i,(page,why) in enumerate(cases):
   id=f'bad{i}';self.lua_mod(id,'host.settings.register'+page)
  out=self.run_host()
  for i,(page,why) in enumerate(cases):
   self.assertIn(f'view bad{i} 4 0',out);self.assertRegex(out,f'diagnostic bad{i} .*{re.escape(why)}')
  self.assertIn('view alpha 1 3',out)
 def test_page_from_mod_json(self):
  # the mod's mod.json declares the page (MOD_JSON_PAGE stands in for runtime/mod_data_pages.c): register is refused
  # and get reads the mod.json page's values
  self.lua_mod('both',"host.log('both pace '..host.settings.get('pace')..' on '..tostring(host.settings.get('on')))")
  self.lua_mod('refused',"host.settings.register"+self.V2)
  out=self.run_env({'MOD_JSON_PAGE':'both'})
  self.assertIn('both pace brisk on true',out);self.assertIn('view both 1 0',out)
  out=self.run_env({'MOD_JSON_PAGE':'refused'})
  self.assertRegex(out,"diagnostic refused .*this mod's settings come from its mod.json");self.assertIn('view refused 4 0',out)

if __name__=='__main__':unittest.main()
