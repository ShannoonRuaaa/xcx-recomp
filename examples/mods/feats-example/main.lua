-- Three feats of this mod's own on the Feats screen (Intel > Feats). The mod only declares them and reports counts:
-- the records, tiers, dates and notices are the game's, kept with each save under this mod's id.
local streak = 0

return {
  init = function()
    host.feats.register {
      title = 'Wanderer',
      records = {
        { id = 'defeats', name = 'Enemies defeated', desc = 'Every enemy the party brought down.',
          goals = { 50, 250, 1000, 5000 } },
        { id = 'warps', name = 'Fast travels', desc = 'Times you took the quick way.',
          goals = { 10, 50, 200, 500 } },
        { id = 'streak', name = 'Unbroken', desc = 'Most enemies defeated in a row without the party falling.',
          goals = { 10, 50, 150, 500 } },
      },
    }
  end,
  events = {
    ['host.started'] = function() end,
    -- the Lua state lives across save loads: what belongs to one save starts again
    ['game.save.loaded'] = function() streak = 0 end,
    ['game.enemy.defeated'] = function()
      streak = streak + 1
      host.feats.add('defeats', 1)     -- adds to the record
      host.feats.raise('streak', streak)   -- keeps the record when it is higher
    end,
    ['game.fast.traveled'] = function() host.feats.add('warps', 1) end,
    ['game.party.wiped'] = function() streak = 0 end,
  },
  shutdown = function() end,
}
