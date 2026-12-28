var count = 0;
var message = "IkigaiScript tools";

fun GetCount() { return count; }
fun SetCount(value) { count = value; }
fun GetMessage() { return message; }
fun SetMessage(value) { message = value; }
fun CanMove() { return Host.Get("camera.canMove"); }
fun Increment(args) {
    count = count + args["amount"];
    if (count > 100) { count = 100; }
}
fun DrawCounter() {
    UI.BeginCanvas("bar", 300, 28);
    if (UI.Active()) {
        count = int(UI.MouseX() / 3 + 0.5);
        if (count < 0) { count = 0; }
        if (count > 100) { count = 100; }
    }
    UI.Rect(0, 0, 300, 28, "#182838", true);
    UI.Rect(0, 0, count * 3, 28, "#156F72", true);
    if (UI.Hovered()) {
        UI.Line(UI.MouseX(), 0, UI.MouseX(), 28, "#8BEED7");
    }
    UI.DrawText(8, 6, "Drag to set the count", "#FFFFFF");
    UI.EndCanvas();
}
fun MoveUp(args) {
    var values = dictionary();
    values["x"] = 0;
    values["y"] = 1;
    values["z"] = 0;
    Host.Call("camera.move", values);
}
fun Log(args) {
    var values = dictionary();
    values["message"] = message;
    Host.Call("debug.log", values);
}
