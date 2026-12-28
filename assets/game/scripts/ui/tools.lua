local count = 0
local message = "Lua tools"

function GetCount() return count end
function SetCount(value) count = value end
function GetMessage() return message end
function SetMessage(value) message = value end
function CanMove() return Host.Get("camera.canMove") end
function Increment(args) count = math.min(100, count + args.amount) end
function DrawCounter()
    UI.BeginCanvas("bar", 300, 28)
    if UI.Active() then
        count = math.max(0, math.min(100, math.floor(UI.MouseX() / 3 + 0.5)))
    end
    UI.Rect(0, 0, 300, 28, "#182838", true)
    UI.Rect(0, 0, count * 3, 28, "#156F72", true)
    if UI.Hovered() then
        UI.Line(UI.MouseX(), 0, UI.MouseX(), 28, "#8BEED7")
    end
    UI.DrawText(8, 6, "Drag to set the count", "#FFFFFF")
    UI.EndCanvas()
end
function MoveUp(args) Host.Call("camera.move", {x = 0, y = 1, z = 0}) end
function Log(args) Host.Call("debug.log", {message = message}) end
