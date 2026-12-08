-- Run against the shipped Lua controller, using engine-style event callbacks.
local prefix = "Games/The Long Way/TheLongWay/run3/lua/chapters/tlwcao/"
local doors, timers, trains, starts, mode
function disableTimer(name) timers[name] = false end
function enableTimer(name) timers[name] = true end
function openDoor(name)
    if doors[name] == "closed" then doors[name] = "opening" end
end
function closeDoor(name)
    -- Original engine ignores close commands until opening has completed.
    if doors[name] == "open" then doors[name] = "closing" end
end
function startTrain(name)
    local id = tonumber(string.sub(name, -1))
    for _, door in ipairs(caoElevators[id].doors) do
        assert(doors[door] == "closed", "train started with an open door")
    end
    if not trains[name] then starts[id] = starts[id] + 1 end
    trains[name] = true
end
function reverseTrain(name)
    if mode == "original" then startTrain(name) end
end
function runScript(path) dofile("Games/The Long Way/TheLongWay/" .. path) end
dofile(prefix .. "elevators.lua")

local function reset()
    doors, timers, trains, starts = {}, {}, {}, {0, 0}
    caoElevatorsReset()
    for id = 1, 2 do
        for _, name in ipairs(caoElevators[id].doors) do doors[name] = "closed" end
    end
end
local function button(id, floor)
    dofile(prefix .. "lift" .. id .. "_" .. floor .. ".lua")
end
local function enter(id, floor)
    dofile(prefix .. "elev" .. id .. "_" .. floor .. "_trig.lua")
end
local function occupancy(id, inside)
    local event = inside and "enter" or "leave"
    dofile(prefix .. "elev" .. id .. "_occupancy_" .. event .. ".lua")
end
local function tick(id)
    assert(timers["lift" .. id .. "_1"])
    dofile(prefix .. "lift" .. id .. "_1c.lua")
end
local function finishOpening(id)
    for _, name in ipairs(caoElevators[id].doors) do
        if doors[name] == "opening" then doors[name] = "open" end
    end
end
local function finishClosing(id)
    for index, name in ipairs(caoElevators[id].doors) do
        if doors[name] == "closing" then
            doors[name] = "closed"
            dofile(prefix .. "elev" .. id .. "_door" .. index .. "_closed.lua")
        end
    end
end
local function arrive(id, floor)
    assert(trains["elevator" .. id])
    -- A riding passenger can cross the landing trigger before the endpoint.
    enter(id, floor)
    assert(caoElevators[id].phase == "moving")
    trains["elevator" .. id] = false
    dofile(prefix .. "elev" .. id .. "_" .. floor .. "_arrive.lua")
    assert(caoElevators[id].floor == floor)
    local first = (floor - 1) * 2 + 1
    assert(doors[caoElevators[id].doors[first]] == "opening")
    assert(not trains["elevator" .. id])
end
local function boardAndRide(id, from)
    button(id, from)
    -- Repeat button presses and an early entry while the doors are opening.
    button(id, from)
    enter(id, from)
    assert(not trains["elevator" .. id])
    finishOpening(id)
    tick(id)
    assert(caoElevators[id].phase == "boarding", "doors closed before ten seconds")
    button(id, from)
    tick(id)
    finishClosing(id)
    assert(trains["elevator" .. id])
    local count = starts[id]
    enter(id, from)
    button(id, 3 - from)
    assert(starts[id] == count, "duplicate call restarted train")
    arrive(id, 3 - from)
    enter(id, 3 - from)
    assert(not trains["elevator" .. id], "arrival caused immediate return")
end

local scenarios = 0
for _, engine in ipairs({"original", "port"}) do
    mode = engine
    for id = 1, 2 do
        reset()
        -- Call at ground while already there, then at upper while already there.
        boardAndRide(id, 1)
        boardAndRide(id, 2)
        scenarios = scenarios + 2
        reset()
        -- Fetch from ground to upper, board, and ride back.
        button(id, 2)
        assert(trains["elevator" .. id])
        assert(doors[caoElevators[id].doors[3]] == "closed")
        arrive(id, 2)
        assert(caoElevators[id].phase == "boarding")
        boardAndRide(id, 2)
        -- Ride upstairs, finish unloading, then fetch to ground.
        boardAndRide(id, 1)
        finishOpening(id)
        for n = 1, 2 do tick(id) end
        finishClosing(id)
        button(id, 1)
        finishClosing(id)
        arrive(id, 1)
        boardAndRide(id, 1)
        scenarios = scenarios + 2
    end
    reset()
    -- Independent simultaneous journeys and a queued opposite-floor call.
    button(1, 2)
    button(2, 1)
    button(1, 1)
    finishOpening(2)
    enter(2, 1)
    tick(2)
    tick(2)
    finishClosing(2)
    arrive(1, 2)
    assert(caoElevators[2].phase == "moving")
    finishOpening(1)
    for n = 1, 2 do tick(1) end
    assert(caoElevators[1].phase == "closing")
    finishClosing(1)
    arrive(1, 1)
    arrive(2, 2)
    -- Empty boarding windows and arrival windows close after exactly two
    -- five-second ticks, without sending an empty lift to the other floor.
    reset()
    for id = 1, 2 do
        button(id, 1)
        finishOpening(id)
        tick(id)
        button(id, 1) -- no extension of an existing opening window
        assert(doors[caoElevators[id].doors[1]] == "open")
        tick(id)
        assert(doors[caoElevators[id].doors[1]] == "closing")
        finishClosing(id)
        assert(caoElevators[id].phase == "idle" and starts[id] == 0)
        enter(id, 1)
        assert(starts[id] == 0, "closed idle lift reacted to entry")
        boardAndRide(id, 1)
        finishOpening(id)
        tick(id)
        assert(doors[caoElevators[id].doors[3]] == "open")
        tick(id)
        finishClosing(id)
        assert(caoElevators[id].phase == "idle" and starts[id] == 1)
    end
    -- Occupied arrivals never close or serve a queued empty fetch. The cabin
    -- volume remains occupied throughout travel, without a new enter on arrival.
    reset()
    for id = 1, 2 do
        button(id, 1)
        occupancy(id, true)
        finishOpening(id)
        tick(id) -- staying near the entrance must not disarm the ride trigger
        enter(id, 1)
        tick(id)
        tick(id)
        finishClosing(id)
        arrive(id, 2)
        finishOpening(id)
        button(id, 1) -- caller on the other floor must wait for the passenger
        for n = 1, 6 do tick(id) end
        assert(caoElevators[id].phase == "unloading")
        assert(not trains["elevator" .. id])
        assert(doors[caoElevators[id].doors[3]] ~= "closing")
        occupancy(id, false)
        finishOpening(id)
        tick(id)
        assert(doors[caoElevators[id].doors[3]] == "open")
        tick(id)
        finishClosing(id)
        assert(trains["elevator" .. id], "queued call lost after passenger exited")
        arrive(id, 1)
        finishOpening(id)
        tick(id)
        tick(id)
        finishClosing(id)
        assert(caoElevators[id].phase == "idle")
    end
    reset()
    for id = 1, 2 do
        button(id, 1)
        occupancy(id, true)
        enter(id, 1)
        occupancy(id, false) -- boarded then changed mind
        finishOpening(id)
        tick(id)
        tick(id)
        finishClosing(id)
        assert(starts[id] == 0, "departed on cancelled passenger journey")
        -- Reenter during idle closure: reopen rather than trap the passenger.
        button(id, 1)
        finishOpening(id)
        tick(id)
        tick(id)
        occupancy(id, true)
        finishClosing(id)
        tick(id) -- original doors could not reverse until closure completed
        finishOpening(id)
        for n = 1, 4 do tick(id) end
        assert(not trains["elevator" .. id])
        assert(doors[caoElevators[id].doors[1]] ~= "closing")
    end
    -- Map reload resets both controllers and their direction/queue/timers.
    reset()
    for id = 1, 2 do
        assert(caoElevators[id].floor == 1 and caoElevators[id].direction == 1)
        assert(caoElevators[id].phase == "idle" and not timers["lift" .. id .. "_1"])
    end
end
print("PASS: " .. scenarios .. " lift scenarios; concurrency, queue, reload, and door interlocks in both engine modes")
