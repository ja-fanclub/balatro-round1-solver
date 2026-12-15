-- Overlay test driver (test-only; inert unless OVERLAY_TEST_OUT is set).
--
-- Plays scripted round-1 states and, for each, writes <out>/case_NNN.png (the game's frame) and
-- <out>/case_NNN.json (the true state), so the overlay's screenshot reader can be checked against
-- ground truth. Launched by overlay/testing/run_game_test.sh.
--
--   OVERLAY_TEST_OUT=<dir>          where to write (required)
--   OVERLAY_TEST_N=<n>              cases per window size (default 30)
--   OVERLAY_TEST_SIZES=WxH,...      window sizes in points (default 1512x945)
--   OVERLAY_TEST_SEED=<n>           randomisation seed (default 1)
--   OVERLAY_TEST_QUIT=1             quit the game when done

local OUT = os.getenv('OVERLAY_TEST_OUT')
if not OUT then return end

local N = tonumber(os.getenv('OVERLAY_TEST_N') or '30')
local SEED = tonumber(os.getenv('OVERLAY_TEST_SEED') or '1')
local SIZES = {}
for w, h in (os.getenv('OVERLAY_TEST_SIZES') or '1512x945'):gmatch('(%d+)x(%d+)') do
	SIZES[#SIZES + 1] = { tonumber(w), tonumber(h) }
end

local DECKS = { 'Red Deck', 'Blue Deck', 'Yellow Deck', 'Green Deck', 'Black Deck', 'Magic Deck', 'Nebula Deck',
	'Ghost Deck', 'Abandoned Deck', 'Checkered Deck', 'Zodiac Deck', 'Painted Deck', 'Anaglyph Deck', 'Plasma Deck',
	'Erratic Deck' }
local RANK = { ['2'] = '2', ['3'] = '3', ['4'] = '4', ['5'] = '5', ['6'] = '6', ['7'] = '7', ['8'] = '8', ['9'] = '9',
	['10'] = '10', Jack = 'J', Queen = 'Q', King = 'K', Ace = 'A' }
local SUIT = { Spades = 'S', Hearts = 'H', Clubs = 'C', Diamonds = 'D' }

local function log(msg)
	print('OVERLAY_TEST ' .. msg)
	local f = io.open(OUT .. '/driver.log', 'a')
	if f then f:write(os.date('%H:%M:%S ') .. msg .. '\n'); f:close() end
end

-- The real mouse must not hover anything (it would enlarge cards): pin it to a corner.
love.mouse.getPosition = function() return 2, 2 end
love.mouse.isDown = function() return false end

local function code(card)
	return (RANK[card.base.value] or '?') .. (SUIT[card.base.suit] or '?')
end

local function json(v)
	local t = type(v)
	if t == 'table' then
		if #v > 0 or next(v) == nil then
			local parts = {}
			for _, x in ipairs(v) do parts[#parts + 1] = json(x) end
			return '[' .. table.concat(parts, ',') .. ']'
		end
		local keys, parts = {}, {}
		for k in pairs(v) do keys[#keys + 1] = k end
		table.sort(keys)
		for _, k in ipairs(keys) do parts[#parts + 1] = json(tostring(k)) .. ':' .. json(v[k]) end
		return '{' .. table.concat(parts, ',') .. '}'
	elseif t == 'string' then
		return '"' .. v:gsub('\\', '\\\\'):gsub('"', '\\"') .. '"'
	elseif t == 'boolean' or t == 'number' then
		return tostring(v)
	end
	return 'null'
end

local function locked()
	for _, v in pairs(G.CONTROLLER.locks or {}) do if v then return true end end
	return false
end

-- Coroutine helpers, resumed once per frame.
local function now() return love.timer.getTime() end
local function wait(s)
	local t = now() + s
	while now() < t do coroutine.yield() end
end
local function wait_until(cond, timeout, what)
	local t = now() + (timeout or 30)
	while not cond() do
		if now() > t then
			local name = '?'
			for k, v in pairs(G.STATES) do if v == G.STATE then name = k end end
			error(string.format('timeout waiting for %s (state %s, hand %d, deck %d, paused %s, locks %s)',
				what or '?', name, G.hand and #G.hand.cards or -1, G.deck and #G.deck.cards or -1,
				tostring(G.SETTINGS.paused), tostring(locked()))
				.. ' queue: ' .. (function()
					local out = {}
					for qn, q in pairs(G.E_MANAGER.queues) do
						for k = 1, math.min(#q, 3) do
							local e = q[k]
							local info = e.func and debug.getinfo(e.func, 'S')
							out[#out + 1] = string.format('%s#%d %s %s blk=%s %s:%s', qn, #q, e.trigger, e.timer,
								tostring(e.blocking), info and info.short_src or '?', info and info.linedefined or '?')
						end
					end
					return table.concat(out, ' | ')
				end)())
		end
		coroutine.yield()
	end
end

local function in_hand_state()
	return G.STATE == G.STATES.SELECTING_HAND and G.hand and G.hand.cards
		and #G.hand.cards > 0 and G.deck and G.GAME and G.GAME.current_round
end

local function to_menu()
	if G.STATE == G.STATES.MENU and G.MAIN_MENU_UI then return end
	G.FUNCS.go_to_menu()
	wait_until(function() return G.STATE == G.STATES.MENU and G.MAIN_MENU_UI and not locked() end,
		40, 'main menu')
	wait(1)
end

local function start_run(deck, seed)
	to_menu()   -- starting a run from inside another one leaves the screen-wipe lock stuck
	G.SETTINGS.paused = false
	G.GAME.viewed_back = Back(get_deck_from_name(deck))
	G.blind_select_opts = nil   -- the previous run's buttons linger in this global
	G.FUNCS.start_run(nil, { stake = 1, seed = seed })
	wait_until(function() return G.STATE == G.STATES.BLIND_SELECT and G.blind_select and G.blind_select_opts
		and G.blind_select_opts.small and not locked() end, 40, 'blind select')
	wait(1.2)
	local e = G.blind_select_opts.small:get_UIE_by_ID('select_blind_button')
	G.FUNCS.select_blind(e)
	wait_until(in_hand_state, 40, 'hand')
	wait_until(function() return #G.hand.cards >= G.hand.config.card_limit or #G.deck.cards == 0 end, 20, 'full hand')
	wait(2.0)
end

local function shuffled_indices(n, k)
	local idx = {}
	for i = 1, n do idx[i] = i end
	for i = n, 2, -1 do
		local j = math.random(i)
		idx[i], idx[j] = idx[j], idx[i]
	end
	local out = {}
	for i = 1, k do out[i] = idx[i] end
	return out
end

local function capture(path)
	local done = false
	love.graphics.captureScreenshot(function(img)
		local data = img:encode('png')
		local f = io.open(path, 'wb')
		f:write(data:getString())
		f:close()
		done = true
	end)
	wait_until(function() return done end, 10, 'screenshot')
end

local function one_case(i, size)
	local deck = DECKS[math.random(#DECKS)]
	local contrast = math.random() < 0.3
	if G.SETTINGS.colourblind_option ~= contrast then
		G.SETTINGS.colourblind_option = contrast
		G.FUNCS.refresh_contrast_mode()
	end
	start_run(deck, 'OVT' .. SEED .. 'X' .. i)

	-- Mid-round: discard 1-5 random cards (sometimes twice).
	local real_discards = 0
	for _ = 1, (math.random() < 0.35 and (math.random() < 0.3 and 2 or 1) or 0) do
		if G.GAME.current_round.discards_left > 0 then
			for _, k in ipairs(shuffled_indices(#G.hand.cards, math.random(1, 5))) do
				G.hand:add_to_highlighted(G.hand.cards[k], true)
			end
			G.FUNCS.discard_cards_from_highlighted(nil)
			real_discards = real_discards + 1
			wait(0.5)
			wait_until(in_hand_state, 30, 'redraw')
			wait_until(function() return #G.hand.cards >= G.hand.config.card_limit or #G.deck.cards == 0 end, 20, 'refill')
			wait(1.8)
		end
	end
	-- Shown counters: anything 0-5 (the game only reads them, so this is safe for a screenshot).
	if math.random() < 0.6 then G.GAME.current_round.discards_left = math.random(0, 5) end
	if math.random() < 0.4 then G.GAME.current_round.hands_left = math.random(1, 5) end
	-- Raised (selected) cards.
	local raised = math.random() < 0.25 and math.random(1, 3) or 0
	for _, k in ipairs(shuffled_indices(#G.hand.cards, raised)) do
		G.hand:add_to_highlighted(G.hand.cards[k], true)
	end
	-- The View Deck table (as when hovering the deck).
	local table_shown = math.random() < 0.7 and raised == 0
	if table_shown then G.CONTROLLER.held_buttons.triggerleft = true end
	wait(1.5)

	local hand = {}
	for _, c in ipairs(G.hand.cards) do hand[#hand + 1] = { x = c.T.x, code = code(c), raised = c.highlighted or false } end
	table.sort(hand, function(a, b) return a.x < b.x end)
	local codes, raised_codes = {}, {}
	for _, c in ipairs(hand) do
		codes[#codes + 1] = c.code
		if c.raised then raised_codes[#raised_codes + 1] = c.code end
	end
	local remaining = {}
	for _, c in ipairs(G.deck.cards) do remaining[code(c)] = (remaining[code(c)] or 0) + 1 end
	local name = string.format('%s/case_%03d', OUT, i)
	local pw, ph = love.graphics.getPixelDimensions()
	local truth = {
		deck = (G.GAME.selected_back and G.GAME.selected_back.name or '?'):gsub(' Deck$', ''),
		hand = codes,
		raised = raised_codes,
		handLimit = G.hand.config.card_limit,
		discards = G.GAME.current_round.discards_left,
		hands = G.GAME.current_round.hands_left,
		deckCount = { #G.deck.cards, G.deck.config.card_limit },
		remaining = remaining,
		tableShown = table_shown,
		highContrast = contrast,
		realDiscards = real_discards,
		window = { size[1], size[2] },
		pixels = { pw, ph },
	}
	local f = io.open(name .. '.json', 'w')
	f:write(json(truth))
	f:close()
	capture(name .. '.png')
	G.CONTROLLER.held_buttons.triggerleft = nil
	log(string.format('case %d: %s hand=%s discards=%d table=%s', i, truth.deck, table.concat(codes, ' '),
		truth.discards, tostring(table_shown)))
end

local driver = coroutine.create(function()
	wait_until(function() return G.STATE == G.STATES.MENU and G.MAIN_MENU_UI end, 120, 'main menu')
	wait(1)
	-- A fresh (throwaway) profile has most decks locked, and a locked deck is drawn as a padlock on the
	-- draw pile. Unlock every deck in this test profile so the pile shows the real deck back.
	for _, c in pairs(G.P_CENTERS) do
		if c.set == 'Back' then c.unlocked = true; c.discovered = true end
	end
	math.randomseed(SEED)
	local i = 0
	for _, size in ipairs(SIZES) do
		love.window.updateMode(size[1], size[2], { fullscreen = false })
		wait(1.5)
		for _ = 1, N do
			i = i + 1
			local ok, err = pcall(one_case, i, size)
			if not ok then log('case ' .. i .. ' failed: ' .. tostring(err)) end
		end
	end
	log('done ' .. i)
	if os.getenv('OVERLAY_TEST_QUIT') == '1' then love.event.quit() end
end)

local update = Game.update
function Game:update(dt)
	update(self, dt)
	if coroutine.status(driver) == 'suspended' then
		local ok, err = coroutine.resume(driver)
		if not ok then log('driver error: ' .. tostring(err)) end
	end
end
