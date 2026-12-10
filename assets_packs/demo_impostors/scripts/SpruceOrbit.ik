// Drag left to orbit, drag right to rotate the sun. Hold the middle button
// to compare the full mesh at exactly the same position and camera angle.
var yaw = 180.0;
var pitch = 10.0;
var radius = 14.0;
var sunYaw = -42.0;
var meshVisible = false;
fun OnUpdate(dt) {
    if (!Inputs.CanUseMouse()) { return; }
    var scene = Scenes.GetCurrentScene();
    var delta = Inputs.GetMouseDelta();
    var dx = delta.x;
    var dy = delta.y;
    var cameraMoved = false;
    if (Inputs.GetMouseButtonDown(MouseButton.BUTTON_LEFT)) {
        cameraMoved = true;
        yaw = yaw + dx * 0.4;
        pitch = pitch + dy * 0.3;
        if (pitch < -3.0) { pitch = -3.0; }
        if (pitch > 45.0) { pitch = 45.0; }
    }
    if (Inputs.GetMouseButtonDown(MouseButton.BUTTON_RIGHT)) {
        sunYaw = sunYaw + dx * 0.45;
        scene.FindActorByName("Sun").GetTransform().SetLocalRotation(Quaternion(Vector3(36.0, sunYaw, 0.0)));
    }
    var wheel = Inputs.GetMouseWheelDelta();
    var scroll = wheel.y;
    if (scroll != 0.0) {
        cameraMoved = true;
        radius = radius - scroll;
        if (radius < 8.0) { radius = 8.0; }
        if (radius > 35.0) { radius = 35.0; }
    }
    if (cameraMoved) {
        var camera = owner.GetTransform();
        var heading = Quaternion(Vector3(0.0, yaw, 0.0));
        var tilt = Quaternion(Vector3(pitch, 0.0, 0.0));
        camera.SetLocalRotation(Quaternion.Multiply(heading, tilt));
        var target = Vector3(0.0, 3.3, 0.0);
        var offset = camera.GetLocalForward() * radius;
        camera.SetLocalPosition(target - offset);
    }
    var compare = Inputs.GetMouseButtonDown(MouseButton.BUTTON_MIDDLE);
    if (compare) {
        if (meshVisible) { return; }
        scene.FindActorByName("Reference spruce").SetActive(true);
        scene.FindActorByName("Spruce impostor").SetActive(false);
        meshVisible = true;
    } else {
        if (!meshVisible) { return; }
        scene.FindActorByName("Reference spruce").SetActive(false);
        scene.FindActorByName("Spruce impostor").SetActive(true);
        meshVisible = false;
    }
}
