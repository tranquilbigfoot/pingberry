import bb.cascades 1.4

// One message in a MessageList. It is used for other messages of the same kind while the list
// scrolls, so everything about the message is set again in fill(). Parts that are made once are
// kept and hidden: every part takes time on the phone, and one must not be removed while it is
// tapped. MessagePreview.qml copies the look for the page of the chat theme.
//
// Only the list can be reached from here, through ListItem.view.
Container {
    id: root
    property variant m      // the row, see makeRow() in MessageList.qml

    property string kind: ""
    property string sender: ""
    property string senderName: ""
    property string facePath: ""
    property bool isOwn: false
    property string body: ""
    property string written: ""     // the text, and as HTML if it has links or formatting
    property string html: ""
    property bool hasPieces: false  // joined emoji are shown as pictures, in emojiLines, see showPieces()
    property bool isPing: false
    property bool isDeleted: false
    property bool isText: false
    property string mediaUrl: ""
    property string picture: ""     // of a photo, or the preview of a video
    property bool hasPicture: false
    property string audioPath: ""
    property int duration: 0
    property string size: ""
    property bool loading: false
    property string time: ""
    property string eventId: ""
    property string txnId: ""
    property int status: 1
    property bool firstInGroup: true
    property bool lastInGroup: true
    property bool edited: false
    property string warning: ""
    property string threadRoot: ""
    property int threadSize: 0
    property string quoteId: ""
    property string quoteName: ""
    property string quoteText: ""
    property int faceCount: 0
    property bool pinned: false     // only known while the menu is open

    property variant smallColor: isOwn && !root.ListItem.view.nativeStyle ? root.ListItem.view.ownMetaColor : root.ListItem.view.metaColor

    // The trackpad is on it, or on the button of a voice message. BB10's own highlight would lie
    // over the text, so there is a frame behind the card or bubble instead.
    property bool buttonLit: false
    property bool lit: root.navigation.wantsHighlight || buttonLit
    property string key: eventId !== "" ? eventId : txnId
    navigation.defaultHighlightEnabled: false
    property bool framed: key !== "" && root.ListItem.view.litKey === key
    background: framed && root.ListItem.view.nativeStyle ? root.ListItem.view.frameColor : Color.Transparent
    onLitChanged: { root.ListItem.view.light(key, lit); }
    onKeyChanged: { if (lit) root.ListItem.view.light(key, true); }

    onMChanged: { fill(); }
    onCreationCompleted: { fill(); }

    function fill() {
        var d = m; // only once, as it is converted each time
        if (!d || !d.kind) return;
        kind = d.kind;
        sender = d.sender;
        senderName = d.senderName;
        facePath = d.facePath;
        isOwn = d.isOwn;
        body = d.body;
        isPing = d.isPing;
        isDeleted = d.msgType === "m.deleted";
        isText = d.msgType === "m.text";
        html = d.html !== "" ? root.ListItem.view.joinedEmoji(d.html) : "";
        written = root.ListItem.view.joinedEmoji(d.text);
        showPieces(root.html === "" && d.text ? root.ListItem.view.emojiPieces(d.text) : []);
        mediaUrl = d.mediaUrl;
        picture = d.picture;
        hasPicture = d.hasPicture;
        audioPath = d.audioPath;
        duration = d.duration;
        size = d.size;
        loading = d.loading;
        time = d.time;
        eventId = d.eventId;
        txnId = d.txnId;
        status = d.status;
        firstInGroup = d.first;
        lastInGroup = d.last;
        edited = d.edited;
        warning = d.warning;
        threadRoot = d.threadRoot;
        threadSize = d.threadSize;
        quoteName = d.quoteName;
        quoteText = root.ListItem.view.joinedEmoji(d.quoteText);
        quoteId = d.quoteId;

        // Most messages are only text. The rest is made when it is first needed.
        if (mediaPlace.count() === 0) {
            var def = kind === "image" ? imageDef : kind === "file" ? fileDef
                    : kind === "video" ? videoDef : kind === "audio" ? audioDef : null;
            if (def) mediaPlace.add(def.createObject());
        }
        if (quoteId !== "" && quotePlace.count() === 0) quotePlace.add(quoteDef.createObject());
        if (status === 3 && failedPlace.count() === 0) failedPlace.add(failedDef.createObject());
        showReactions(reactionRows, d.cards ? d.reactions : []);
        showReactions(reactionsBelow, d.cards ? [] : d.reactions);
        showFaces(d.faces, d.moreFaces);
    }

    // The phone draws an emoji that is made of several, such as the nodding face, as its parts.
    // So each line that has one is a row of text and pictures, as in other apps for this phone.
    function showPieces(pieces) {
        if (!hasPieces && pieces.length === 0) return;
        while (emojiLines.count() > 0) {
            var old = emojiLines.at(0);
            emojiLines.remove(old);
            old.destroy();
        }
        hasPieces = pieces.length > 0;
        if (!hasPieces) return;

        var rows = [[]];
        for (var i = 0; i < pieces.length; i++) {
            if (pieces[i].picture) {
                rows[rows.length - 1].push(pieces[i]);
                continue;
            }
            var lines = pieces[i].text.split("\n");
            for (var k = 0; k < lines.length; k++) {
                if (k > 0) rows.push([]);
                if (lines[k] !== "") rows[rows.length - 1].push({ text: lines[k] });
            }
        }

        var view = root.ListItem.view;
        var size = root.isPing ? 56 : 36;
        for (var r = 0; r < rows.length; r++) {
            var row = pieceRowDef.createObject();
            var parts = rows[r];
            var pictures = 0, letters = 0;
            for (var p = 0; p < parts.length; p++) {
                if (parts[p].picture) pictures++;
                else letters += parts[p].text.length;
            }
            if (parts.length === 0) parts = [{ text: " " }]; // an empty line
            if (letters === 0) letters = 1;
            for (var q = 0; q < parts.length; q++) {
                if (parts[q].picture) {
                    var image = pieceImageDef.createObject();
                    image.imageSource = parts[q].picture;
                    image.preferredWidth = size;
                    image.preferredHeight = size;
                    row.add(image);
                } else {
                    var label = pieceTextDef.createObject();
                    label.textStyle.base = view.emojiStyle;
                    label.textStyle.fontSize = root.isPing ? FontSize.XLarge : FontSize.Medium;
                    label.textStyle.fontWeight = root.isPing ? FontWeight.Bold : FontWeight.Default;
                    label.textStyle.color = root.isPing ? Color.create(view.dark ? "#FF5C6C" : "#D01530")
                                          : root.isDeleted ? view.metaColor : view.textColor;
                    label.textStyle.fontStyle = root.isDeleted ? FontStyle.Italic : FontStyle.Default;
                    label.maxWidth = Math.max(60, Math.floor((view.contentWidth - pictures * size) * parts[q].text.length / letters));
                    label.text = parts[q].text;
                    row.add(label);
                }
            }
            emojiLines.add(row);
        }
    }

    // Up to four in a line
    function showReactions(place, reactions) {
        for (var i = 0; i < reactions.length; i++) {
            var at = Math.floor(i / 4);
            if (place.count() <= at) place.add(reactionRowDef.createObject());
            if (place.at(at).count() <= i % 4) place.at(at).add(reactionDef.createObject());
            var item = place.at(at).at(i % 4);
            item.key = reactions[i].key;
            item.shown = root.ListItem.view.shownEmoji(reactions[i].key);
            item.count = reactions[i].count;
            item.mine = reactions[i].mine;
        }
        for (var row = 0; row < place.count(); row++) {
            place.at(row).visible = row * 4 < reactions.length;
            for (var j = 0; j < place.at(row).count(); j++) place.at(row).at(j).visible = row * 4 + j < reactions.length;
        }
    }

    // Who has read it, in a bubble: up to three faces, or two and how many more
    function showFaces(faces, more) {
        while (facePlace.count() < faces.length) facePlace.add(faceDef.createObject());
        for (var i = 0; i < facePlace.count(); i++) {
            facePlace.at(i).visible = i < faces.length;
            if (i < faces.length) facePlace.at(i).imageSource = faces[i];
        }
        faceCount = faces.length;
        moreFaces.text = more > 0 ? "+" + more : "";
    }

    // Always the same color for the same person
    function nameColor(userId, dark) {
        var colors = dark
            ? ["#5CD6B0", "#7FB8FF", "#FFB070", "#E59BFF", "#FF8FA3", "#D6D65C"]
            : ["#067A5B", "#1F62B5", "#A85400", "#8A36AB", "#B8274A", "#6B6B00"];
        var sum = 0;
        for (var i = 0; i < userId.length; i++) sum = (sum * 31 + userId.charCodeAt(i)) % 9973;
        return colors[sum % colors.length];
    }

    function clock(ms) {
        var s = Math.floor(ms / 1000);
        return Math.floor(s / 60) + ":" + (s % 60 < 10 ? "0" : "") + (s % 60);
    }

    // It was jumped to
    property bool found: eventId !== "" && root.ListItem.view.foundId === eventId
    onFoundChanged: {
        if (found) flash.play();
        else flash.stop();
    }

    // The menu that comes in from the side after a long press
    contextMenuHandler: ContextMenuHandler {
        onPopulating: {
            // Nothing can be done with one that isn't sent, or was deleted
            if (root.eventId === "" || root.isDeleted) event.abort();
            else root.pinned = root.ListItem.view.isPinned(root.eventId);
        }
    }
    contextActions: [
        ActionSet {
            title: root.senderName
            subtitle: root.time
            ActionItem {
                title: qsTr("Reply")
                imageSource: "file:///usr/share/icons/bb_action_reply.png"
                enabled: root.ListItem.view.aroundId === ""
                onTriggered: { root.ListItem.view.reply(root.eventId); }
            }
            ActionItem {
                title: qsTr("React")
                imageSource: "asset:///images/btn_smiley.png"
                onTriggered: { root.ListItem.view.react(root.eventId); }
            }
            ActionItem {
                title: qsTr("Thread")
                imageSource: "file:///usr/share/icons/bb_action_sendtextmessage.png"
                enabled: root.ListItem.view.threadId === ""
                onTriggered: { root.ListItem.view.openThread(root.threadRoot !== "" ? root.threadRoot : root.eventId); }
            }
            ActionItem {
                title: qsTr("Copy")
                imageSource: "file:///usr/share/icons/bb_action_open.png"
                enabled: root.written !== ""
                onTriggered: { root.ListItem.view.copy(root.written); }
            }
            ActionItem {
                title: qsTr("Edit")
                imageSource: "file:///usr/share/icons/ic_edit.png"
                enabled: root.isOwn && root.isText && root.ListItem.view.aroundId === ""
                onTriggered: { root.ListItem.view.edit(root.eventId); }
            }
            ActionItem {
                title: root.pinned ? qsTr("Unpin") : qsTr("Pin")
                imageSource: "file:///usr/share/icons/bb_action_markassaved.png"
                onTriggered: { root.ListItem.view.setPinned(root.eventId, !root.pinned); }
            }
            ActionItem {
                title: qsTr("Profile")
                imageSource: "file:///usr/share/icons/ic_add_contact.png"
                enabled: !root.isOwn
                onTriggered: { root.ListItem.view.showPerson(root.sender); }
            }
            ActionItem {
                title: qsTr("Report")
                imageSource: "file:///usr/share/icons/bb_action_flag.png"
                enabled: !root.isOwn
                onTriggered: { root.ListItem.view.report(root.eventId); }
            }
            DeleteActionItem {
                title: qsTr("Delete")
                enabled: root.isOwn
                onTriggered: { root.ListItem.view.askDelete(root.eventId); }
            }
        }
    ]

    attachedObjects: [
        ComponentDefinition {
            id: pieceRowDef
            Container {
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                topMargin: 0; bottomMargin: 0
            }
        },
        ComponentDefinition {
            id: pieceImageDef
            ImageView {
                scalingMethod: ScalingMethod.AspectFit
                loadEffect: ImageViewLoadEffect.None
                verticalAlignment: VerticalAlignment.Center
                leftMargin: 0; rightMargin: 0
            }
        },
        ComponentDefinition {
            id: pieceTextDef
            Label {
                multiline: true
                textFormat: TextFormat.Plain
                content.flags: TextContentFlag.EmoticonsOff
                verticalAlignment: VerticalAlignment.Center
                leftMargin: 0; rightMargin: 0
                topMargin: 0; bottomMargin: 0
            }
        },
        // What it answers. The accent color shows as a line on the left.
        ComponentDefinition {
            id: quoteDef
            Container {
                visible: root.quoteId !== ""
                background: Color.create(root.ListItem.view.accent)
                leftPadding: 6
                topMargin: 4; bottomMargin: 8
                Container {
                    background: root.ListItem.view.barColor
                    leftPadding: 14; rightPadding: 14; topPadding: 6; bottomPadding: 6
                    Label {
                        visible: root.quoteName !== ""
                        text: root.quoteName
                        textFormat: TextFormat.Plain
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.Bold
                        textStyle.color: Color.create(root.ListItem.view.accent)
                        bottomMargin: 0
                    }
                    Label {
                        text: root.quoteText
                        textFormat: TextFormat.Plain
                        content.flags: TextContentFlag.EmoticonsOff
                        multiline: true
                        autoSize.maxLineCount: 2
                        textStyle.base: root.ListItem.view.emojiStyle
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: root.ListItem.view.metaColor
                        topMargin: 0
                    }
                }
                gestureHandlers: [
                    TapHandler { onTapped: { root.ListItem.view.openQuote(root.quoteId, root.threadRoot); } }
                ]
            }
        },
        // A photo
        ComponentDefinition {
            id: imageDef
            Container {
                layout: DockLayout {}
                background: root.ListItem.view.pageColor
                topMargin: 4
                Label {
                    text: qsTr("Photo")
                    visible: root.picture === ""
                    textStyle.color: root.ListItem.view.metaColor
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                }
                ImageView {
                    imageSource: root.picture
                    scalingMethod: ScalingMethod.AspectFill
                    preferredWidth: root.ListItem.view.contentWidth
                    preferredHeight: root.ListItem.view.contentWidth * (root.ListItem.view.compact ? 0.55 : 0.75)
                }
                gestureHandlers: [
                    TapHandler {
                        onTapped: {
                            if (root.hasPicture) root.ListItem.view.openPhoto(root.mediaUrl, root.picture, root.body.split("\n")[0]);
                        }
                    }
                ]
            }
        },
        // A file: its name and size, and what is written with it
        ComponentDefinition {
            id: fileDef
            Container {
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                topMargin: 4
                ImageView {
                    imageSource: "asset:///images/file.png"
                    preferredWidth: 72; preferredHeight: 72
                    verticalAlignment: VerticalAlignment.Center
                }
                Container {
                    leftMargin: 16
                    verticalAlignment: VerticalAlignment.Center
                    Label {
                        text: root.body.split("\n")[0]
                        textFormat: TextFormat.Plain
                        multiline: true
                        autoSize.maxLineCount: 3
                        textStyle.color: root.ListItem.view.textColor
                        bottomMargin: 0
                    }
                    Label {
                        text: root.loading ? qsTr("Downloading...") : root.size
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: root.smallColor
                        topMargin: 0
                    }
                }
                gestureHandlers: [
                    TapHandler { onTapped: { root.ListItem.view.openFile(root.eventId, root.txnId); } }
                ]
            }
        },
        // A video: its preview if there is one, and a button to play it
        ComponentDefinition {
            id: videoDef
            Container {
                topMargin: 4
                Container {
                    layout: DockLayout {}
                    background: Color.create("#2A3038")
                    ImageView {
                        imageSource: root.picture
                        visible: root.hasPicture
                        scalingMethod: ScalingMethod.AspectFill
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                    }
                    Container {
                        preferredWidth: root.ListItem.view.contentWidth
                        preferredHeight: root.ListItem.view.contentWidth * (!root.hasPicture ? 0.35 : root.ListItem.view.compact ? 0.55 : 0.6)
                    }
                    ImageView {
                        visible: !root.loading
                        imageSource: root.ListItem.view.art + "btn_play.png"
                        preferredWidth: 110; preferredHeight: 110
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                    }
                    ActivityIndicator {
                        visible: root.loading
                        running: root.loading
                        preferredWidth: 110; preferredHeight: 110
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                    }
                }
                Label {
                    text: root.loading ? qsTr("Downloading...") : qsTr("Video  %1").arg(root.size)
                    textStyle.fontSize: FontSize.XSmall
                    textStyle.color: root.smallColor
                }
                gestureHandlers: [
                    TapHandler { onTapped: { root.ListItem.view.openFile(root.eventId, root.txnId); } }
                ]
            }
        },
        // A voice message
        ComponentDefinition {
            id: audioDef
            Container {
                id: voice
                property bool playing: root.audioPath !== "" && root.ListItem.view.playing === root.audioPath
                preferredWidth: root.ListItem.view.contentWidth
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                ImageButton {
                    id: voiceButton
                    property bool lit: voiceButton.navigation.wantsHighlight
                    onLitChanged: { root.buttonLit = lit; }
                    defaultImageSource: root.ListItem.view.art + (voice.playing ? "btn_pause.png" : "btn_play.png")
                    disabledImageSource: "asset:///images/btn_play_off.png"
                    preferredWidth: 80; preferredHeight: 80
                    verticalAlignment: VerticalAlignment.Center
                    enabled: root.audioPath !== ""
                    onClicked: {
                        if (voice.playing) root.ListItem.view.pause();
                        else root.ListItem.view.play(root.audioPath);
                    }
                }
                Container {
                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                    verticalAlignment: VerticalAlignment.Center
                    leftPadding: 16
                    ProgressIndicator {
                        fromValue: 0
                        toValue: Math.max(root.duration, 1)
                        value: voice.playing ? root.ListItem.view.audioAt : 0
                        horizontalAlignment: HorizontalAlignment.Fill
                    }
                    Label {
                        text: root.audioPath === "" ? qsTr("Voice message")
                                                    : root.clock(voice.playing ? root.ListItem.view.audioAt : root.duration)
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: root.smallColor
                    }
                }
            }
        },
        // Below a message that could not be sent
        ComponentDefinition {
            id: failedDef
            Container {
                visible: root.status === 3
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                Container {
                    topPadding: 14; bottomPadding: 14; rightPadding: 30 // room for the finger
                    Label {
                        text: qsTr("Try again")
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.Bold
                        textStyle.color: Color.create(root.ListItem.view.accent)
                    }
                    gestureHandlers: [
                        TapHandler { onTapped: { root.ListItem.view.sendAgain(root.txnId); } }
                    ]
                }
                Container {
                    topPadding: 14; bottomPadding: 14; leftPadding: 30; rightPadding: 14
                    Label {
                        text: qsTr("Delete")
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: Color.create(root.ListItem.view.dark ? "#FF9A8A" : "#B3261E")
                    }
                    gestureHandlers: [
                        TapHandler { onTapped: { root.ListItem.view.forget(root.txnId); } }
                    ]
                }
            }
        },
        ComponentDefinition {
            id: faceDef
            ImageView {
                preferredWidth: root.ListItem.view.compact ? 32 : 36
                preferredHeight: root.ListItem.view.compact ? 32 : 36
                scalingMethod: ScalingMethod.AspectFit
                verticalAlignment: VerticalAlignment.Center
                leftMargin: 0; rightMargin: 3
            }
        },
        ComponentDefinition {
            id: reactionRowDef
            Container {
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                topMargin: 6; bottomMargin: 0
            }
        },
        ComponentDefinition {
            id: reactionDef
            Container {
                id: reaction
                property string key: ""
                property string shown: ""   // the same, as our fonts have it
                property int count: 0
                property bool mine: false
                // The outer color is visible as a border
                background: Color.create(mine ? root.ListItem.view.accent : (root.ListItem.view.dark ? "#3A444F" : "#C3CBD3"))
                leftPadding: 2; rightPadding: 2; topPadding: 2; bottomPadding: 2
                rightMargin: 8
                Container {
                    background: root.ListItem.view.barColor
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    leftPadding: 12; rightPadding: 12; topPadding: 6; bottomPadding: 6
                    Label {
                        // Some apps allow any text, or their own pictures
                        text: reaction.key.indexOf("mxc://") === 0 ? qsTr("Custom") : reaction.shown.substring(0, 20)
                        textFormat: TextFormat.Plain
                        content.flags: TextContentFlag.EmoticonsOff
                        textStyle.base: root.ListItem.view.emojiStyle
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: root.ListItem.view.textColor
                        verticalAlignment: VerticalAlignment.Center
                    }
                    Label {
                        text: reaction.count
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: root.ListItem.view.textColor
                        verticalAlignment: VerticalAlignment.Center
                        leftMargin: 8
                    }
                }
                gestureHandlers: [
                    TapHandler { onTapped: { root.ListItem.view.toggleReaction(root.eventId, reaction.key); } }
                ]
            }
        }
    ]
    animations: [
        FadeTransition {
            id: flash
            delay: 200
            duration: 350
            fromOpacity: 1; toOpacity: 0.25
            repeatCount: 2
            onEnded: { root.opacity = 1; }
            onStopped: { root.opacity = 1; }
        }
    ]

    // An item is only as wide as what is in it otherwise, and ours belong on the right
    minWidth: root.ListItem.view.rowWidth
    horizontalAlignment: HorizontalAlignment.Fill
    topPadding: root.ListItem.view.nativeStyle ? (!firstInGroup ? 0 : root.ListItem.view.compact ? 4 : 8)
                                               : (!firstInGroup ? 0 : root.ListItem.view.compact ? 2 : 8)

    // Around a bubble, the frame is as high above it as below, and the space to the message
    // before is outside of it. Cards are close together, so theirs is the whole item.
    Container {
        minWidth: root.ListItem.view.rowWidth
        horizontalAlignment: HorizontalAlignment.Fill
        background: root.framed && !root.ListItem.view.nativeStyle ? root.ListItem.view.frameColor : Color.Transparent
        leftPadding: root.ListItem.view.compact ? 8 : 16; rightPadding: root.ListItem.view.compact ? 8 : 16
        topPadding: root.ListItem.view.nativeStyle ? 0 : 4; bottomPadding: root.ListItem.view.nativeStyle ? 0 : 4

        Container {
            // In the Native style our own are on the left
            horizontalAlignment: root.isOwn !== root.ListItem.view.nativeStyle ? HorizontalAlignment.Right : HorizontalAlignment.Left
            // Cards all have the same width, bubbles are as wide as they need
            minWidth: root.ListItem.view.nativeStyle ? root.ListItem.view.cardWidth : 0
            maxWidth: root.ListItem.view.nativeStyle ? root.ListItem.view.cardWidth : root.ListItem.view.bubbleWidth
            layout: DockLayout {}
            // While it is pressed, and while its menu is open
            opacity: root.ListItem.active || root.ListItem.selected ? 0.7 : 1

            // The card or bubble, stretched behind the content. Messages in a row share a card, and
            // only the last of them has the edge. It has the color of the theme for others, and is
            // grey for us.
            ImageView {
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                imageSource: (!root.ListItem.view.nativeStyle ? (root.isOwn ? root.ListItem.view.art + "bubble_out" : "asset:///images/bubble_in")
                              : !root.lastInGroup ? "asset:///images/card_mid"
                              : root.isOwn ? "asset:///images/card_out" : root.ListItem.view.art + "card_in") +
                             (root.ListItem.view.dark ? "_dark" : "_light") + ".amd"
            }

            Container {
                horizontalAlignment: root.ListItem.view.nativeStyle ? HorizontalAlignment.Fill : HorizontalAlignment.Left
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                leftPadding: root.ListItem.view.nativeStyle ? root.ListItem.view.cardPadding : 20
                rightPadding: root.ListItem.view.nativeStyle ? root.ListItem.view.cardPadding : 20
                topPadding: root.ListItem.view.nativeStyle && !root.firstInGroup ? 2 : root.ListItem.view.compact ? 8 : root.ListItem.view.nativeStyle ? 14 : 12
                // The colored edge is part of the picture behind it
                bottomPadding: !root.ListItem.view.nativeStyle ? (root.ListItem.view.compact ? 8 : 10)
                             : !root.lastInGroup ? 2 : root.ListItem.view.compact ? 22 : 28

                // Our picture is on the left, theirs on the right
                Container {
                    visible: root.ListItem.view.nativeStyle && root.isOwn
                    minWidth: root.ListItem.view.faceSize; maxWidth: root.ListItem.view.faceSize
                    rightMargin: root.ListItem.view.cardPadding
                    verticalAlignment: VerticalAlignment.Top
                    ImageView {
                        visible: root.firstInGroup
                        imageSource: root.facePath !== "" ? root.facePath : "asset:///images/default_avatar.png"
                        preferredWidth: root.ListItem.view.faceSize; preferredHeight: root.ListItem.view.faceSize
                        scalingMethod: ScalingMethod.AspectFill
                    }
                }

                Container {
                    // Negative: as wide as it needs to be
                    layoutProperties: StackLayoutProperties { spaceQuota: root.ListItem.view.nativeStyle ? 1 : -1 }

                    // A bubble only has the name, and only if it isn't clear who it is
                    Label {
                        visible: !root.ListItem.view.nativeStyle && !root.isOwn && root.firstInGroup && root.ListItem.view.showNames
                        text: root.senderName
                        textFormat: TextFormat.Plain
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.Bold
                        textStyle.color: Color.create(root.nameColor(root.sender, root.ListItem.view.dark))
                        bottomMargin: 2
                        gestureHandlers: [
                            TapHandler { onTapped: { root.ListItem.view.showPerson(root.sender); } }
                        ]
                    }
                    Container {
                        visible: root.ListItem.view.nativeStyle && root.firstInGroup
                        horizontalAlignment: HorizontalAlignment.Fill
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        bottomMargin: 2
                        Label {
                            text: root.senderName
                            textFormat: TextFormat.Plain
                            textStyle.base: root.ListItem.view.emojiStyle
                            textStyle.fontSize: FontSize.Small
                            textStyle.fontWeight: FontWeight.Bold
                            textStyle.color: !root.isOwn && root.ListItem.view.showNames ? Color.create(root.nameColor(root.sender, root.ListItem.view.dark))
                                                                                         : root.ListItem.view.textColor
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            gestureHandlers: [
                                TapHandler { onTapped: { root.ListItem.view.showPerson(root.sender); } }
                            ]
                        }
                        Label {
                            text: root.time
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: root.ListItem.view.metaColor
                            verticalAlignment: VerticalAlignment.Center
                            leftMargin: 12
                        }
                    }

                    Container {
                        id: quotePlace
                        bottomMargin: root.quoteId !== "" ? 8 : 0
                    }
                    Container { id: mediaPlace }

                    // The text. On a card it has a mark in front: how far ours got, or a dot.
                    // Tapping it shows who has read it.
                    Container {
                        visible: root.written !== "" || (root.ListItem.view.nativeStyle && root.isOwn)
                        horizontalAlignment: root.ListItem.view.nativeStyle ? HorizontalAlignment.Fill : HorizontalAlignment.Left
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Container {
                            visible: root.ListItem.view.nativeStyle
                            topPadding: 10
                            rightPadding: 10; bottomPadding: 10 // room for the finger
                            rightMargin: 0
                            verticalAlignment: VerticalAlignment.Top
                            gestureHandlers: [
                                TapHandler { onTapped: { if (root.isOwn) root.ListItem.view.showReaders(root.eventId); } }
                            ]
                            ImageView {
                                imageSource: "asset:///images/" + (root.isOwn ? ["clock", "sent", "read", "failed"][root.status] : "dot") + ".png"
                                preferredWidth: 28; preferredHeight: 28
                            }
                        }
                        Container {
                            layoutProperties: StackLayoutProperties { spaceQuota: root.ListItem.view.nativeStyle ? 1 : -1 }
                            Label {
                                text: root.html !== "" ? root.html : root.written
                                textFormat: root.html !== "" ? TextFormat.Html : TextFormat.Plain
                                content.flags: root.html !== "" ? (TextContentFlag.ActiveText | TextContentFlag.EmoticonsOff) : TextContentFlag.EmoticonsOff
                                activeTextHandler: ActiveTextHandler {
                                    onTriggered: { if (root.ListItem.view.openLink(event.href)) event.abort(); }
                                }
                                visible: root.written !== "" && !root.hasPieces
                                multiline: true
                                autoSize.maxLineCount: 200
                                textStyle.base: root.ListItem.view.emojiStyle
                                textStyle.fontSize: root.isPing ? FontSize.XLarge : FontSize.Medium
                                textStyle.fontWeight: root.isPing ? FontWeight.Bold : FontWeight.Default
                                textStyle.color: root.isPing ? Color.create(root.ListItem.view.dark ? "#FF5C6C" : "#D01530")
                                               : root.isDeleted ? root.ListItem.view.metaColor : root.ListItem.view.textColor
                                textStyle.fontStyle: root.isDeleted ? FontStyle.Italic : FontStyle.Default
                            }
                            Container {
                                id: emojiLines
                                visible: root.hasPieces
                            }
                        }
                    }

                    Label {
                        visible: root.ListItem.view.nativeStyle && root.edited
                        text: qsTr("Edited")
                        textStyle.fontSize: FontSize.XXSmall
                        textStyle.color: root.ListItem.view.metaColor
                        topMargin: 0
                    }

                    Label {
                        visible: root.warning !== ""
                        text: root.warning
                        textStyle.fontSize: FontSize.XXSmall
                        textStyle.fontWeight: FontWeight.Bold
                        textStyle.color: Color.create(root.ListItem.view.dark ? "#FF9A8A" : "#B3261E")
                        topMargin: 2
                    }

                    // Below the text in a bubble. The faces take the place of the ticks.
                    Container {
                        visible: !root.ListItem.view.nativeStyle
                        horizontalAlignment: HorizontalAlignment.Right
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        topMargin: 2
                        Label {
                            text: root.edited ? qsTr("Edited  %1").arg(root.time) : root.time
                            textStyle.fontSize: FontSize.XXSmall
                            textStyle.color: root.smallColor
                            verticalAlignment: VerticalAlignment.Center
                        }
                        ImageView {
                            visible: root.isOwn && root.faceCount === 0
                            imageSource: "asset:///images/" + ["clock", "sent", "read", "failed"][root.status] + ".png"
                            preferredWidth: 28; preferredHeight: 28
                            leftMargin: 8
                            verticalAlignment: VerticalAlignment.Center
                        }
                        Container {
                            visible: root.faceCount > 0
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            verticalAlignment: VerticalAlignment.Center
                            // Also room for the finger
                            leftPadding: 14; topPadding: 4; bottomPadding: 4
                            Container {
                                id: facePlace
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                verticalAlignment: VerticalAlignment.Center
                            }
                            Label {
                                id: moreFaces
                                visible: text !== ""
                                textStyle.fontSize: FontSize.XXSmall
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: root.ListItem.view.ownMetaColor
                                verticalAlignment: VerticalAlignment.Center
                                leftMargin: 2; rightMargin: 0
                            }
                            gestureHandlers: [
                                TapHandler { onTapped: { root.ListItem.view.showReaders(root.eventId); } }
                            ]
                        }
                    }

                    Container { id: failedPlace }

                    // Reactions and the thread are on the card, but below a bubble
                    Container { id: reactionRows }
                    Container {
                        visible: root.ListItem.view.nativeStyle && root.threadSize > 0
                        background: root.ListItem.view.barColor
                        topMargin: 6
                        leftPadding: 18; rightPadding: 18; topPadding: 10; bottomPadding: 10
                        Label {
                            text: root.threadSize === 1 ? qsTr("Thread: %1 reply").arg(root.threadSize) : qsTr("Thread: %1 replies").arg(root.threadSize)
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.fontWeight: FontWeight.Bold
                            textStyle.color: Color.create(root.ListItem.view.accent)
                        }
                        gestureHandlers: [
                            TapHandler { onTapped: { root.ListItem.view.openThread(root.eventId); } }
                        ]
                    }
                }

                // Only the first of theirs keeps room for it, to have more for the text of the
                // others. Ours all do, to line up below the name.
                Container {
                    visible: root.ListItem.view.nativeStyle && !root.isOwn && root.firstInGroup
                    minWidth: root.ListItem.view.faceSize; maxWidth: root.ListItem.view.faceSize
                    leftMargin: root.ListItem.view.cardPadding
                    verticalAlignment: VerticalAlignment.Top
                    gestureHandlers: [
                        TapHandler { onTapped: { root.ListItem.view.showPerson(root.sender); } }
                    ]
                    ImageView {
                        imageSource: root.facePath !== "" ? root.facePath : "asset:///images/default_avatar.png"
                        preferredWidth: root.ListItem.view.faceSize; preferredHeight: root.ListItem.view.faceSize
                        scalingMethod: ScalingMethod.AspectFill
                    }
                }
            }
        }
        Container {
            id: reactionsBelow
            horizontalAlignment: root.isOwn ? HorizontalAlignment.Right : HorizontalAlignment.Left
        }
        Container {
            visible: !root.ListItem.view.nativeStyle && root.threadSize > 0
            horizontalAlignment: root.isOwn ? HorizontalAlignment.Right : HorizontalAlignment.Left
            background: root.ListItem.view.barColor
            topMargin: 6
            leftPadding: 18; rightPadding: 18; topPadding: 10; bottomPadding: 10
            Label {
                text: root.threadSize === 1 ? qsTr("Thread: %1 reply").arg(root.threadSize) : qsTr("Thread: %1 replies").arg(root.threadSize)
                textStyle.fontSize: FontSize.XSmall
                textStyle.fontWeight: FontWeight.Bold
                textStyle.color: Color.create(root.ListItem.view.accent)
            }
            gestureHandlers: [
                TapHandler { onTapped: { root.ListItem.view.openThread(root.eventId); } }
            ]
        }
    }
}
