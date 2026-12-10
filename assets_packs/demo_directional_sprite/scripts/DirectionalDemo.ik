// Start on a baked view so full wheel notches settle on a sharp silhouette.
var orbit = 157.5;
var targetOrbit = 157.5;

fun OnUpdate(dt) {
    var animation = owner.GetDirectionalSpriteAnimation();
    if (!Inputs.CanUseMouse()) {
        animation.Play("idle");
        return;
    }
    // Play keeps the current phase when the requested clip is already active.
    if (Inputs.GetMouseButtonDown(MouseButton.BUTTON_LEFT)) {
        animation.Play("walk");
    } else {
        animation.Play("idle");
    }

    if (Inputs.GetMouseButtonDown(MouseButton.BUTTON_RIGHT)) {
        var scene = Scenes.GetCurrentScene();
        var view = scene.FindActorByName("Camera").GetTransform();
        var lamp = scene.FindActorByName("Key light").GetTransform();
        var delta = Inputs.GetMouseDelta();
        var dx = delta.x;
        var dy = delta.y;
        // Camera forward is +Z. Screen right points opposite the transform's +X.
        var shift = view.GetRight() * dx + view.GetUp() * dy;
        lamp.SetLocalPosition(lamp.GetLocalPosition() - shift * 0.015);
    }

    // Traverse intermediate angles even when a wheel reports only whole notches.
    var wheel = Inputs.GetMouseWheelDelta();
    var scroll = wheel.y;
    targetOrbit = targetOrbit + scroll * 22.5;
    var step = targetOrbit - orbit;
    if (step == 0.0) { return; }
    var limit = dt * 150.0;
    var lower = 0.0 - limit;
    if (step > limit) { step = limit; }
    if (step < lower) { step = lower; }
    orbit = orbit + step;
    if (orbit >= 360.0) {
        orbit = orbit - 360.0;
        targetOrbit = targetOrbit - 360.0;
    }
    if (orbit < 0.0) {
        orbit = orbit + 360.0;
        targetOrbit = targetOrbit + 360.0;
    }
    var camera = Scenes.GetCurrentScene().FindActorByName("Camera").GetTransform();
    var yaw = Quaternion(Vector3(0.0, orbit, 0.0));
    var pitch = Quaternion(Vector3(24.0, 0.0, 0.0));
    camera.SetLocalRotation(Quaternion.Multiply(yaw, pitch));
    var target = owner.GetTransform().GetLocalPosition() + Vector3(0.0, 1.1, 0.0);
    camera.SetLocalPosition(target - camera.GetLocalForward() * 7.5);
}
