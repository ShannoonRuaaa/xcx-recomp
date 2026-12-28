-- calls.c is the same mod in C: tests/mod_wasm_test.py wants the same calls from both, in the same order.
local n, last = 0, 0
local power = 0
return {
  init = function() n = 100 end,
  shutdown = function() end,
  events = {
    ['host.started'] = function() host.action.toast('started') power = host.settings.get('power') end,
    ['game.save.loaded'] = function() n = 0 last = 0 power = host.settings.get('power') end,
    ['game.party.wiped'] = function(e) if host.action.toast('wiped') ~= true or host.action.tutorial() ~= true then host.action.toast('refused') end end,
    ['game.fast.traveled'] = function(e) host.action.flag('trips', n % 4) end,
    ['game.zone.entered'] = function(e) host.action.give(3, e.zone, 1) if e.from ~= 1500 then host.action.toast('from') end end,
    ['game.chest.dropped'] = function(e) if e.rank == 1 then host.action.give(4, e.row, 1) end end,
    ['game.enemy.defeated'] = function(e)
      if e.own == 0 then return end
      n = n + 1
      if e.family == last then host.action.flag('streak', n % 30) end
      last = e.family
      if e.row % 50 == 0 then host.action.give(e.kind % 60 + 1, e.row, host.flag('badge') + host.value('kills')) end
      if n % 100 == 0 then host.action.toast('a hundred') end
      if host.has('event.seq') and not host.has('game.nothing') and n % 97 == 0 then host.action.flag('seen', host.limits.event_queue) end
      if n % 101 == 0 then host.action.give(2, e.time, 1) end
      if n % 500 == 0 then host.action.flag('power', host.settings.get('power')) end
    end,
  },
}
