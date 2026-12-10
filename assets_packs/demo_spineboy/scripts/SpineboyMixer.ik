dynamic selector = null;
dynamic duration = null;
dynamic stage = null;
dynamic player = null;
var currentClip = "";
var previousWidth = 0.0;
var previousHeight = 0.0;

fun OnStart() {
    var scene = Scenes.GetCurrentScene();
    selector = scene.FindActorByName("Animation").GetComboBox();
    duration = scene.FindActorByName("Mix duration").GetSlider();
    stage = owner.GetParent().GetTransform();
    player = owner.GetSpine();
}

fun OnUpdate(dt) {
    var size = Window.GetPixelSize();
    if (size.x > 0.0 && size.y > 0.0 && (size.x != previousWidth || size.y != previousHeight)) {
        var scale = size.x / 800.0;
        if (size.y / 540.0 < scale) { scale = size.y / 540.0; }
        stage.SetLocalScale(Vector3(scale, scale, 1.0));
        stage.SetLocalPosition(Vector3((size.x - 800.0 * scale) * 0.5, (size.y - 540.0 * scale) * 0.5, 0.0));
        previousWidth = size.x;
        previousHeight = size.y;
    }
    var nextClip = selector.GetSelectedText();
    if (nextClip != currentClip) {
        Debug.Assert(player.Play(nextClip, true, duration.GetValue()), "Could not play Spine clip " + nextClip);
        currentClip = nextClip;
    }
    player.Advance(dt);
}
