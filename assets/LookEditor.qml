import bb.cascades 1.0
import bb.cascades.pickers 1.0

// Shows and changes our name and picture: the usual ones, or those for one room. It has to
// stay around as long as the app, as its connections to matrixApi do.
Container {
    id: look
    property string roomId: ""      // empty for the usual ones
    property string note: ""
    property bool active: false     // on screen, and waiting for answers
    property bool busy: false
    property bool loaded: false
    property string savedName: ""
    property string savedPicture: ""    // the address, or empty
    property string typedName: ""
    property string picturePath: ""     // what is shown, as a local file
    property string newPicture: ""      // chosen, but not saved
    property bool removed: false
    property bool changed: loaded && (typedName !== savedName || newPicture !== "" || removed)

    horizontalAlignment: HorizontalAlignment.Fill

    function load(room) {
        roomId = room;
        active = true;
        busy = true;
        loaded = false;
        savedName = "";
        savedPicture = "";
        typedName = "";
        nameField.text = "";
        picturePath = "";
        newPicture = "";
        removed = false;
        lookStatus.text = "";
        matrixApi.loadProfile(room);
    }

    function stop() {
        active = false;
    }

    function save() {
        var changes = {};
        if (typedName !== savedName) changes.name = typedName;
        if (newPicture !== "") changes.picture = newPicture;
        else if (removed) changes.picture = "";
        busy = true;
        lookStatus.text = "";
        matrixApi.saveProfile(roomId, changes);
    }

    onCreationCompleted: {
        matrixApi.profileLoaded.connect(function(room, name, picture) {
            if (!active || room !== roomId || changed) return;
            busy = false;
            savedName = name;
            typedName = name;
            nameField.text = name;
            savedPicture = picture;
            picturePath = picture !== "" ? matrixApi.localMediaUrl(picture) : "";
            loaded = true;
        });
        matrixApi.profileSaved.connect(function(room) {
            if (!active || room !== roomId) return;
            load(room); // shows what the server has now
            lookStatus.text = qsTr("Saved.");
        });
        matrixApi.profileFailed.connect(function(room, message) {
            if (!active || room !== roomId) return;
            busy = false;
            lookStatus.text = message;
        });
        matrixApi.mediaDownloaded.connect(function(mxc, localPath) {
            if (active && mxc === savedPicture && newPicture === "" && !removed) picturePath = localPath;
        });
    }

    attachedObjects: [
        FilePicker {
            id: lookPicker
            type: FileType.Picture
            title: qsTr("Choose a Picture")
            onFileSelected: {
                var path = selectedFiles[0];
                look.newPicture = path;
                look.removed = false;
                look.picturePath = (path.indexOf("/") === 0 ? "file://" : "") + path;
            }
        }
    ]

    ImageView {
        imageSource: look.picturePath !== "" ? look.picturePath : "asset:///images/default_avatar.png"
        preferredWidth: 200; preferredHeight: 200
        scalingMethod: ScalingMethod.AspectFill
        horizontalAlignment: HorizontalAlignment.Center
    }
    Label {
        text: matrixApi.userId
        textFormat: TextFormat.Plain
        textStyle.fontSize: FontSize.Small
        textStyle.color: Color.create("#888888")
        horizontalAlignment: HorizontalAlignment.Center
    }
    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        Button {
            text: qsTr("Choose picture")
            enabled: look.loaded && !look.busy
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            onClicked: { lookPicker.open(); }
        }
        Button {
            text: qsTr("Remove")
            enabled: look.loaded && !look.busy && look.picturePath !== ""
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            onClicked: {
                look.newPicture = "";
                look.removed = look.savedPicture !== "";
                look.picturePath = "";
            }
        }
    }
    Label {
        text: qsTr("Name")
        textStyle.fontWeight: FontWeight.Bold
        topMargin: 30
    }
    TextField {
        id: nameField
        hintText: qsTr("The name that others see")
        enabled: look.loaded && !look.busy
        onTextChanging: { look.typedName = text; }
        onTextChanged: { look.typedName = text; }
    }
    Button {
        text: look.busy && look.loaded ? qsTr("Saving...") : qsTr("Save")
        enabled: look.changed && !look.busy
        horizontalAlignment: HorizontalAlignment.Fill
        topMargin: 20
        onClicked: { look.save(); }
    }
    Button {
        visible: look.roomId !== ""
        text: qsTr("Use my usual look")
        enabled: look.loaded && !look.busy
        horizontalAlignment: HorizontalAlignment.Fill
        topMargin: 20
        onClicked: {
            look.newPicture = "";
            look.removed = false;
            look.typedName = look.savedName;
            look.busy = true;
            lookStatus.text = "";
            matrixApi.saveProfile(look.roomId, { usual: true });
        }
    }
    ActivityIndicator {
        visible: look.busy
        running: look.busy
        preferredWidth: 80; preferredHeight: 80
        horizontalAlignment: HorizontalAlignment.Center
    }
    Label {
        id: lookStatus
        text: ""
        visible: text !== ""
        multiline: true
    }
    Label {
        text: look.note
        multiline: true
        textStyle.fontSize: FontSize.XSmall
        textStyle.color: Color.create("#888888")
        topMargin: 20
    }
}
