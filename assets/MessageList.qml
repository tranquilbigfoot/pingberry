import bb.cascades 1.4
import "MessageRows.js" as Rows

// The messages of a chat, a thread, or an old part of a chat. The newest is the first item and
// the list goes from the bottom to the top: so it opens at the newest message and stays there,
// and older ones are added at the other end without moving what is on the screen.
//
// The items (MessageItem.qml) are used again for other messages while scrolling. They only see
// their row and this list, so everything they need is a property or a function here.
ListView {
    id: list
    property variant page           // the chat page. Not for bindings, as it is set late.
    property variant pane           // main.qml
    property string roomId: ""
    property string threadId: ""
    property string aroundId: ""

    // The look
    property bool nativeStyle: true
    property bool compact: false
    property bool dark: false
    property bool overPhoto: false  // there is a photo behind the messages
    property real rowWidth: 720
    property real faceSize: 84
    property real cardPadding: 16
    property real cardWidth: 656
    property real bubbleWidth: 576
    property real contentWidth: 500
    property variant textColor
    property variant metaColor
    property variant ownMetaColor
    property variant barColor
    property variant pageColor
    property string accent: "#888888"
    property string art: ""
    property variant emojiStyle

    // Names have colors when more than one other person writes here. That includes people who
    // have since left the room.
    property bool groupChat: false
    property bool severalSenders: false
    property string otherSender: ""
    property bool showNames: groupChat || severalSenders

    property string playing: ""     // the voice message that is played
    property int audioAt: matrixApi.audioPositionMs
    property string foundId: ""     // the message that was jumped to

    // The message with the frame, where the trackpad is. Between two messages, or a message and
    // its button, nothing has the highlight for a moment, and the frame would flicker. So it
    // only goes when that lasts.
    property string litKey: ""
    property int litTimes: 0
    property variant frameColor: Color.create("#80" + accent.substring(1))
    function light(key, on) {
        if (key === "") return;
        if (on) {
            litTimes++;
            litKey = key;
        } else if (key === litKey) {
            accountService.wait(200, "unlight " + roomId + " " + (++litTimes));
        }
    }
    function shownEmoji(key) {
        return emoji.shown(key);
    }
    function emojiPieces(text) {
        return emoji.pieces(text);
    }
    function joinedEmoji(text) {
        return emoji.joined(text);
    }

    onNativeStyleChanged: { restyle(); }

    layout: StackListLayout { orientation: LayoutOrientation.BottomToTop }
    // Between the newest bubble and the message box. A card has room below it already.
    bottomPadding: nativeStyle ? 0 : 16 // and 4 in the item
    // The beginning is at the bottom. Reading older messages isn't interrupted by new ones.
    stickToEdgePolicy: ListViewStickToEdgePolicy.Beginning
    dataModel: ArrayDataModel { id: rows }
    function itemType(data, indexPath) {
        return data.kind;
    }

    // What a message is doesn't change, so an item only has the parts for one kind
    listItemComponents: [
        ListItemComponent { type: "text"; MessageItem { m: ListItemData } },
        ListItemComponent { type: "image"; MessageItem { m: ListItemData } },
        ListItemComponent { type: "video"; MessageItem { m: ListItemData } },
        ListItemComponent { type: "file"; MessageItem { m: ListItemData } },
        ListItemComponent { type: "audio"; MessageItem { m: ListItemData } },
        // A day, or something like "Anna joined"
        ListItemComponent {
            type: "line"
            Container {
                id: line
                // Nothing can be done with it, so the trackpad goes past it
                navigation.focusPolicy: NavigationFocusPolicy.NotFocusable
                navigation.defaultHighlightEnabled: false
                minWidth: line.ListItem.view.rowWidth
                horizontalAlignment: HorizontalAlignment.Fill
                topPadding: ListItemData.small ? 12 : 24; bottomPadding: 4
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    layout: DockLayout {}
                    // Keeps the text readable on a photo
                    ImageView {
                        visible: line.ListItem.view.overPhoto
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        imageSource: line.ListItem.view.dark ? "asset:///images/bubble_in_dark.amd" : "asset:///images/bubble_in_light.amd"
                    }
                    Container {
                        leftPadding: 20; rightPadding: 20; topPadding: 6; bottomPadding: 6
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        Label {
                            text: ListItemData.text
                            textFormat: TextFormat.Plain
                            textStyle.fontSize: ListItemData.small ? FontSize.XXSmall : FontSize.XSmall
                            textStyle.color: line.ListItem.view.metaColor
                        }
                    }
                }
            }
        },
        ListItemComponent {
            type: "older"
            Container {
                id: older
                minWidth: older.ListItem.view.rowWidth
                horizontalAlignment: HorizontalAlignment.Fill
                topPadding: 20; bottomPadding: 10
                Button {
                    enabled: !older.ListItem.view.loadingOlder
                    text: older.ListItem.view.loadingOlder ? qsTr("Loading...") : qsTr("Load older messages")
                    horizontalAlignment: HorizontalAlignment.Center
                    onClicked: { older.ListItem.view.loadOlder(); }
                }
            }
        }
    ]

    attachedObjects: [
        ListScrollStateHandler {
            id: scrollState
            onFirstVisibleItemChanged: { list.fillIfNear(); }
            onAtEndChanged: { list.fillIfNear(); }
        }
    ]

    onCreationCompleted: {
        // These connections stay when the page is gone. roomId is empty then.
        accountService.waited.connect(function(what) {
            if (!roomId) return;
            if (what === "fill " + roomId) fillIfNear();
            if (what === "unlight " + roomId + " " + litTimes) litKey = "";
            if (jumpingTo !== "" && what === "jump " + jumpingTo) jump();
            if (foundId !== "" && what === "found " + foundId) foundId = "";
            if (what.indexOf("unsent ") === 0) removeUnsent(what.substring(7));
        });
        matrixApi.audioPlaybackStarted.connect(function(path) {
            if (roomId) playing = path;
        });
        matrixApi.audioPlaybackPaused.connect(function(path) {
            if (roomId && path === playing) playing = "";
        });
        matrixApi.audioPlaybackFinished.connect(function() {
            if (roomId) playing = "";
        });
    }

    // ---- What the items ask for ----

    function openPhoto(url, picture, name) {
        page.showFullImage(matrixApi.localMediaUrl(url) || picture, name);
    }

    function openFile(eventId, txnId) {
        var i = eventId !== "" ? indexOf(eventId) : indexOfUnsent(txnId);
        if (i < 0) return;
        var row = Rows.list[i];
        if (row.loading || row.mediaUrl === "") return;
        var local = row.mediaUrl.indexOf("mxc://") === 0 ? matrixApi.localMediaUrl(row.mediaUrl) : row.mediaUrl;
        if (local !== "") {
            accountService.openFile(local, row.body);
            return;
        }
        row.loading = true; // it opens once it is here
        show(i);
    }

    function openLink(link) {
        return page.openLink(link);
    }

    // Does nothing for our own messages
    function showPerson(userId) {
        page.showPerson(userId);
    }

    function showReaders(eventId) {
        if (matrixApi.isGroupChat(roomId) && matrixApi.readers(roomId, eventId).length > 0) page.showReaders(eventId);
    }

    function openThread(rootId) {
        pane.openThread(page, rootId);
    }

    function openQuote(quoteId, threadRoot) {
        if (threadRoot !== "" && threadId === "") openThread(threadRoot);
        else jumpTo(quoteId);
    }

    function toggleReaction(eventId, key) {
        matrixApi.toggleReaction(roomId, eventId, key);
    }

    function play(path) {
        matrixApi.playAudio(path);
    }

    function pause() {
        matrixApi.pauseAudio();
    }

    function sendAgain(txnId) {
        var i = indexOfUnsent(txnId);
        if (i < 0 || Rows.list[i].status !== 3) return;
        Rows.list[i].status = 0; // first, as it can fail at once
        show(i);
        if (!matrixApi.sendAgain(txnId)) setStatus(txnId, 3);
    }

    function forget(txnId) {
        matrixApi.forgetFailed(txnId);
        // Not from within the tap on a part of it
        accountService.wait(1, "unsent " + txnId);
    }

    // ---- The menu of a message ----

    function isPinned(eventId) {
        return matrixApi.isPinned(roomId, eventId);
    }

    function react(eventId) {
        page.pickReaction(eventId);
    }

    function reply(eventId) {
        page.startReply(eventId);
    }

    function copy(text) {
        accountService.copyText(text);
    }

    function edit(eventId) {
        page.startEdit(eventId);
    }

    function setPinned(eventId, pinned) {
        matrixApi.setPinned(roomId, eventId, pinned);
    }

    function report(eventId) {
        page.askReport(eventId);
    }

    function askDelete(eventId) {
        page.askDelete(eventId);
    }

    // ---- Finding and changing rows ----

    function indexOf(eventId) {
        if (!eventId) return -1;
        for (var i = 0; i < Rows.list.length; i++) {
            if (Rows.list[i].eventId === eventId) return i;
        }
        return -1;
    }

    function indexOfUnsent(txnId) {
        if (!txnId) return -1;
        for (var i = 0; i < Rows.list.length; i++) {
            if (Rows.list[i].txnId === txnId) return i;
        }
        return -1;
    }

    // The message as it is shown, or null. Not for changing it.
    function find(eventId) {
        var i = indexOf(eventId);
        return i >= 0 && Rows.list[i].sender ? Rows.list[i] : null;
    }

    function show(i) {
        rows.replace(i, Rows.list[i]);
    }

    function insertRow(i, row) {
        Rows.list.splice(i, 0, row);
        rows.insert(i, row);
    }

    function removeRow(i) {
        Rows.list.splice(i, 1);
        rows.removeAt(i);
    }

    // Another message in the same place
    function swapRow(i, row) {
        var before = Rows.list[i];
        row.first = before.first;
        row.last = before.last;
        if (row.kind === before.kind) {
            Rows.list[i] = row;
            show(i);
        } else {
            removeRow(i); // it needs another kind of item
            insertRow(i, row);
        }
    }

    function clear() {
        Rows.list = [];
        Rows.pending = [];
        morePending = false;
        olderShown = false;
        rows.clear();
    }

    // ---- Making rows ----

    function belongs(m) {
        if (aroundId !== "") return fillingAround;
        // Answers in a thread only appear there
        if (threadId === "") return !m.threadRoot;
        return m.eventId === threadId || m.threadRoot === threadId;
    }

    function timeText(time) {
        if (time <= 0) return qsTr("Now");
        var d = new Date(time);
        var h = d.getHours();
        var m = d.getMinutes();
        return ((h % 12) || 12) + ":" + (m < 10 ? "0" : "") + m + (h >= 12 ? qsTr(" PM") : qsTr(" AM"));
    }

    function sizeText(bytes) {
        if (bytes <= 0) return "";
        if (bytes < 1024) return qsTr("%1 bytes").arg(bytes);
        if (bytes < 1048576) return qsTr("%1 KB").arg(Math.round(bytes / 1024));
        return qsTr("%1 MB").arg((bytes / 1048576).toFixed(1));
    }

    function dayText(time) {
        var d = new Date(time);
        var now = new Date();
        var midnight = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime();
        if (time >= midnight) return qsTr("Today");
        if (time >= midnight - 86400000) return qsTr("Yesterday");
        var months = [qsTr("January"), qsTr("February"), qsTr("March"), qsTr("April"), qsTr("May"), qsTr("June"), qsTr("July"),
                      qsTr("August"), qsTr("September"), qsTr("October"), qsTr("November"), qsTr("December")];
        var text = d.getDate() + " " + months[d.getMonth()];
        return d.getFullYear() === now.getFullYear() ? text : text + " " + d.getFullYear();
    }

    function sameDay(one, other) {
        return new Date(one).toDateString() === new Date(other).toDateString();
    }

    // A row without a sender: a day, or a status line that belongs to an event
    function makeLine(text, time, eventId, small) {
        return { kind: "line", text: text, timestamp: time, eventId: eventId, small: small, isDay: !small, sender: "" };
    }

    function makeRow(m) {
        if (m.msgType === "m.status") return makeLine(m.body, m.timestamp, m.eventId || "", true);
        var type = m.msgType || "m.text";
        var kinds = { "m.image": "image", "m.video": "video", "m.file": "file", "m.audio": "audio" };
        var row = {
            kind: kinds[type] || "text", msgType: type,
            sender: m.sender || "", senderName: "", faceUrl: "", facePath: "",
            isOwn: m.sender === matrixApi.userId,
            body: m.body || "", formatted: m.formatted || "", text: "", html: "", isPing: false,
            mediaUrl: m.url || "", duration: m.duration || 0, size: "",
            timestamp: m.timestamp || 0, time: "",
            eventId: m.eventId || "", txnId: m.txnId || "",
            status: 1,          // 0=sending, 1=sent, 2=read, 3=failed
            first: true, last: true, // in its card
            edited: m.edited === 1, warning: "",
            replyTo: m.replyTo || "", threadRoot: m.threadRoot || "", threadSize: 0,
            quoteId: "", quoteName: "", quoteText: "",
            picture: "", hasPicture: false, thumbUrl: "", audioPath: "", loading: false,
            reactions: [], cards: nativeStyle,
            faces: [], moreFaces: 0, facesShown: "", facesWaiting: ""
        };
        row.time = timeText(row.timestamp);
        if (row.kind === "file" || row.kind === "video") row.size = sizeText(row.duration);
        setText(row);
        setSender(row);
        setQuote(row);
        if (row.eventId !== "") {
            if (threadId === "") row.threadSize = matrixApi.threadSize(row.eventId);
            row.reactions = matrixApi.reactions(roomId, row.eventId);
        }
        if (row.isOwn) {
            if (m.readByOthers === 1) row.status = 2;
            setReaders(row);
        } else {
            row.warning = matrixApi.messageWarning(row.eventId);
        }

        var remote = row.mediaUrl.indexOf("mxc://") === 0;
        if (row.kind === "image") {
            if (remote) {
                setPhoto(row);
            } else if (row.mediaUrl !== "") {
                row.picture = row.mediaUrl;
                row.hasPicture = true;
            }
        } else if (row.kind === "audio") {
            row.audioPath = remote ? matrixApi.localMediaUrl(row.mediaUrl) : row.mediaUrl;
        } else if (row.kind === "video" && m.thumbnail) {
            row.thumbUrl = m.thumbnail;
            var preview = matrixApi.localMediaUrl(m.thumbnail);
            if (preview !== "") {
                row.picture = preview;
                row.hasPicture = true;
            }
        }
        return row;
    }

    // What is written, also below a photo or file. The first line is the name of those.
    function setText(row) {
        var media = row.kind === "image" || row.kind === "video" || row.kind === "file";
        row.text = row.kind === "audio" ? "" : media ? row.body.split("\n").slice(1).join("\n") : row.body;
        row.isPing = row.msgType === "m.text" && row.body === matrixApi.pingText();
        row.html = pane.messageHtml(row.text, row.formatted);
    }

    function setSender(row) {
        row.senderName = matrixApi.memberName(roomId, row.sender);
        row.faceUrl = matrixApi.memberAvatar(roomId, row.sender);
        row.facePath = row.faceUrl !== "" ? matrixApi.localMediaUrl(row.faceUrl) : "";
    }

    // The message quoted above this one: the one it answers, or else the first of its thread
    function setQuote(row) {
        var inThread = row.threadRoot !== "" && threadId === "";
        row.quoteId = row.replyTo !== "" ? row.replyTo : inThread ? row.threadRoot : "";
        if (row.quoteId === "") return;
        var quote = matrixApi.quote(roomId, row.quoteId);
        row.quoteName = inThread ? (quote.name !== "" ? qsTr("In thread: %1").arg(quote.name) : qsTr("In thread")) : quote.name;
        row.quoteText = quote.text;
    }

    // A copy that is as large as it is shown. The photo itself is for the full screen.
    function setPhoto(row) {
        var path = matrixApi.photoPreview(row.mediaUrl, contentWidth);
        if (path !== "") {
            row.picture = path;
            row.hasPicture = true;
        } else if (row.picture === "") {
            row.picture = matrixApi.photoBlur(row.mediaUrl);
        }
    }

    // Who has read it, if it is ours and in a group: the ticks, and in a bubble up to three
    // faces, or two and how many more. Returns whether something is different now.
    function setReaders(row) {
        if (!row.isOwn || row.eventId === "") return false;
        var userIds = matrixApi.isGroupChat(roomId) ? matrixApi.readers(roomId, row.eventId) : [];
        var changed = userIds.length > 0 && row.status !== 2;
        if (changed) row.status = 2;
        var count = nativeStyle ? 0 : userIds.length > 3 ? 2 : userIds.length;
        var faces = [], state = "", waiting = "";
        for (var i = 0; i < count; i++) {
            var url = matrixApi.memberAvatar(roomId, userIds[i]);
            var path = url !== "" ? matrixApi.roundFace(url) : "";
            if (url !== "" && path === "") waiting += url + " ";
            faces.push(path !== "" ? path : "asset:///images/face.png");
            state += userIds[i] + " " + path + " ";
        }
        if (state !== "") state += userIds.length;
        row.facesWaiting = waiting;
        if (state === row.facesShown) return changed;
        row.facesShown = state;
        row.faces = faces;
        row.moreFaces = count > 0 ? userIds.length - count : 0;
        return true;
    }

    // ---- Adding messages ----

    function noteSender(row) {
        if (!row.sender || row.isOwn) return;
        if (otherSender === "") otherSender = row.sender;
        else if (otherSender !== row.sender) severalSenders = true;
    }

    // Several messages in a row share a card, with the sender's name on the first. Called after
    // rows were added or removed; only those that are different now are shown again.
    function joinCards(from, to) {
        for (var i = Math.max(0, from); i < Rows.list.length && i <= to; i++) {
            var row = Rows.list[i];
            if (!row.sender) continue;
            var first = !continues(row, Rows.list[i + 1]);
            var last = i === 0 || !Rows.list[i - 1].sender || !continues(Rows.list[i - 1], row);
            if (first === row.first && last === row.last) continue;
            row.first = first;
            row.last = last;
            show(i);
        }
    }

    function continues(row, before) {
        return !!before && before.sender === row.sender && row.timestamp - before.timestamp <= 600000;
    }

    // At the bottom, below a heading if the day changed
    function addRow(row) {
        noteSender(row);
        if (row.timestamp <= 0) row.timestamp = new Date().getTime();
        if (Rows.list.length === 0 || !sameDay(row.timestamp, Rows.list[0].timestamp))
            insertRow(0, makeLine(dayText(row.timestamp), row.timestamp, "", false));
        // Before it is shown, so that it doesn't change at once
        if (row.sender) row.first = !continues(row, Rows.list[0]);
        insertRow(0, row);
        joinCards(1, 1);
    }

    function addMessages(messages) {
        groupChat = matrixApi.isGroupChat(roomId);
        for (var i = 0; i < messages.length; i++) {
            if (belongs(messages[i]) && indexOf(messages[i].eventId) < 0) addRow(makeRow(messages[i]));
        }
    }

    // A message of ours that is only being sent
    function addOwn(m) {
        m.sender = matrixApi.userId;
        var row = makeRow(m);
        row.status = 0;
        addRow(row);
        scrollToNewest(true);
    }

    // Messages that could not be sent, from when this chat was open before
    function showFailed() {
        if (aroundId !== "") return;
        var failed = matrixApi.failedMessages(roomId);
        for (var i = 0; i < failed.length; i++) {
            if (!belongs(failed[i]) || indexOfUnsent(failed[i].txnId) >= 0) continue;
            var row = makeRow(failed[i]);
            row.status = 3;
            if (failed[i].previewPath) {
                row.picture = failed[i].previewPath;
                row.hasPicture = true;
            }
            addRow(row);
        }
    }

    // A chat that was just opened. The newest messages fill the screen, and the rest follows
    // when the user scrolls up.
    function start(messages) {
        clear();
        var cut = Math.max(0, messages.length - 12);
        addMessages(messages.slice(cut));
        showFailed();
        Rows.pending = messages.slice(0, cut);
        morePending = cut > 0;
        showOlderButton();
        scrollToNewest(false);
        accountService.wait(300, "fill " + roomId); // in case they don't fill it
    }

    property bool fillingAround: false

    function startAround(messages) {
        fillingAround = true;
        var some = [];
        for (var i = 0; i < messages.length; i++) {
            if (!messages[i].threadRoot || messages[i].eventId === aroundId) some.push(messages[i]);
        }
        addMessages(some);
        fillingAround = false;
        jumpTo(aroundId);
    }

    // ---- Older messages ----

    property double oldestTime: 0       // where they continue
    property string oldestId: ""
    property bool moreHistory: false    // there are more on the phone or the server
    property bool morePending: false    // there are more in Rows.pending
    property bool loadingOlder: false
    property bool olderShown: false     // the button is in the model, after all rows

    function showOlderButton() {
        var wanted = moreHistory && !morePending;
        if (wanted === olderShown) return;
        olderShown = wanted;
        if (wanted) rows.append({ kind: "older" });
        else rows.removeAt(Rows.list.length);
    }

    function noteOldest(messages) {
        if (messages.length > 0) {
            oldestTime = messages[0].timestamp;
            oldestId = messages[0].eventId;
        } else if (oldestId === "") {
            // Nothing but answers in threads so far: there may be more before them
            oldestTime = new Date().getTime();
            oldestId = "$";
        }
        moreHistory = oldestId !== "" && matrixApi.hasOlderMessages(roomId, oldestTime, oldestId);
        showOlderButton();
    }

    function loadOlder() {
        if (loadingOlder || oldestId === "") return;
        loadingOlder = true;
        matrixApi.loadOlderMessages(roomId, oldestTime, oldestId);
    }

    function olderLoaded(messages, more) {
        loadingOlder = false;
        addOlder(messages);
        noteOldest(messages);
        moreHistory = more;
        showOlderButton();
    }

    // When the user comes near the oldest message in the list
    function fillIfNear() {
        if (!morePending) return;
        var at = scrollState.firstVisibleItem;
        if (scrollState.atEnd || (at && at.length > 0 && at[0] >= Rows.list.length - 10)) fillMore();
    }

    function fillMore() {
        var cut = Math.max(0, Rows.pending.length - 10);
        var some = Rows.pending.slice(cut);
        Rows.pending = Rows.pending.slice(0, cut);
        morePending = cut > 0;
        var now = [];
        for (var i = 0; i < some.length; i++) {
            // It may have been edited, unlocked or deleted since
            var m = some[i].msgType === "m.status" ? some[i] : matrixApi.message(roomId, some[i].eventId);
            if (m.eventId) now.push(m);
        }
        addOlder(now);
        showOlderButton();
        if (morePending) accountService.wait(100, "fill " + roomId); // short ones may not be enough
    }

    // At the top. messages has the oldest first.
    function addOlder(messages) {
        var added = [];
        for (var i = messages.length - 1; i >= 0; i--) {
            if (indexOf(messages[i].eventId) < 0) added.push(makeRow(messages[i]));
        }
        if (added.length === 0) return;

        // The heading above the messages so far may be for the same day
        var end = Rows.list.length;
        if (end > 0 && Rows.list[end - 1].isDay && sameDay(Rows.list[end - 1].timestamp, added[0].timestamp)) {
            end--;
            removeRow(end);
        }
        for (var j = 0; j < added.length; j++) {
            noteSender(added[j]);
            Rows.list.push(added[j]);
            var next = added[j + 1];
            if (!next || !sameDay(next.timestamp, added[j].timestamp))
                Rows.list.push(makeLine(dayText(added[j].timestamp), added[j].timestamp, "", false));
        }
        for (var k = end; k < Rows.list.length; k++) {
            var row = Rows.list[k];
            if (row.sender) {
                row.first = !continues(row, Rows.list[k + 1]);
                row.last = k === 0 || !Rows.list[k - 1].sender || !continues(Rows.list[k - 1], row);
            }
            rows.insert(k, row);
        }
        joinCards(end - 1, end - 1);
    }

    // ---- Where the list is ----

    function atNewest() {
        return scrollState.atBeginning;
    }

    function scrollToNewest(animate) {
        list.scrollToPosition(ScrollPosition.Beginning, animate ? ScrollAnimation.Smooth : ScrollAnimation.None);
    }

    property string jumpingTo: ""

    // Scroll to a message, or open it on a page of its own
    function jumpTo(eventId) {
        if (!eventId) return;
        for (var i = 0; i < Rows.pending.length; i++) {
            if (Rows.pending[i].eventId !== eventId) continue;
            while (morePending && indexOf(eventId) < 0) fillMore();
            break;
        }
        if (indexOf(eventId) < 0) {
            if (aroundId !== eventId) pane.openAround(page, eventId);
            return;
        }
        jumpingTo = eventId;
        accountService.wait(100, "jump " + eventId); // once the list knows its new items
    }

    function jump() {
        var eventId = jumpingTo;
        jumpingTo = "";
        var i = indexOf(eventId);
        if (i < 0) return;
        list.scrollToItem([i], ScrollAnimation.None);
        foundId = eventId;
        accountService.wait(2000, "found " + eventId);
    }

    // ---- What happens to messages that are shown ----

    // eventId was loaded or changed, or empty for all
    function refreshQuotes(eventId) {
        for (var i = 0; i < Rows.list.length; i++) {
            var row = Rows.list[i];
            if (!row.sender || row.quoteId === "" || (eventId !== "" && row.quoteId !== eventId)) continue;
            var name = row.quoteName, text = row.quoteText;
            setQuote(row);
            if (name !== row.quoteName || text !== row.quoteText) show(i);
        }
    }

    function refreshWarnings() {
        for (var i = 0; i < Rows.list.length; i++) {
            var row = Rows.list[i];
            if (!row.sender || row.isOwn || row.eventId === "") continue;
            var warning = matrixApi.messageWarning(row.eventId);
            if (warning === row.warning) continue;
            row.warning = warning;
            show(i);
        }
    }

    function refreshReaders() {
        for (var i = 0; i < Rows.list.length; i++) {
            if (Rows.list[i].sender && setReaders(Rows.list[i])) show(i);
        }
    }

    function refreshReactions(eventId) {
        var i = indexOf(eventId);
        if (i < 0 || !Rows.list[i].sender) return; // status lines can't show any
        Rows.list[i].reactions = matrixApi.reactions(roomId, eventId);
        show(i);
    }

    function refreshThread(rootId) {
        var i = indexOf(rootId);
        if (i < 0 || !Rows.list[i].sender) return;
        Rows.list[i].threadSize = matrixApi.threadSize(rootId);
        show(i);
    }

    // Reactions and faces have another place in the other style
    function restyle() {
        for (var i = 0; i < Rows.list.length; i++) {
            if (!Rows.list[i].sender) continue;
            Rows.list[i].cards = nativeStyle;
            setReaders(Rows.list[i]);
            show(i);
        }
    }

    function nameChanged(userId) {
        for (var i = 0; i < Rows.list.length; i++) {
            var row = Rows.list[i];
            if (!row.sender) continue;
            var changed = row.facesShown.indexOf(userId + " ") >= 0 && setReaders(row);
            if (row.sender === userId) {
                setSender(row);
                changed = true;
            }
            if (changed) show(i);
        }
        refreshQuotes("");
    }

    // It was edited or deleted
    function messageChanged(m) {
        var i = indexOf(m.eventId);
        if (i < 0 || !Rows.list[i].sender) return;
        if (m.msgType === "m.deleted") {
            var gone = makeRow(m);
            gone.warning = "";
            gone.reactions = [];
            gone.quoteId = "";
            swapRow(i, gone);
            return;
        }
        var row = Rows.list[i];
        row.formatted = m.formatted || "";
        row.body = m.body;
        row.edited = m.edited === 1;
        setText(row);
        show(i);
    }

    // The real messages in the place of locked ones
    function unlocked(messages) {
        for (var i = 0; i < messages.length; i++) {
            var at = indexOf(messages[i].eventId);
            if (at >= 0 && messages[i].body === "") {
                removeRow(at);
                joinCards(at - 1, at);
            } else if (at >= 0) {
                swapRow(at, makeRow(messages[i]));
                joinCards(at - 1, at + 1);
            }
            refreshQuotes(messages[i].eventId);
        }
    }

    // Returns false if it isn't here
    function messageSent(txnId, eventId) {
        if (indexOfUnsent(txnId) < 0) return false;
        // In case the sync added it as a new one already
        for (var i = Rows.list.length - 1; i >= 0; i--) {
            if (Rows.list[i].eventId === eventId && Rows.list[i].txnId !== txnId) removeRow(i);
        }
        var at = indexOfUnsent(txnId);
        var row = Rows.list[at];
        row.eventId = eventId;
        row.formatted = matrixApi.message(roomId, eventId).formatted || "";
        row.status = 1;
        setText(row);
        setReaders(row);
        show(at);
        joinCards(0, Rows.list.length);
        return true;
    }

    function setStatus(txnId, status) {
        var i = indexOfUnsent(txnId);
        if (i < 0) return;
        Rows.list[i].status = status;
        show(i);
    }

    function removeUnsent(txnId) {
        var i = indexOfUnsent(txnId);
        if (i < 0) return;
        removeRow(i);
        joinCards(i - 1, i);
    }

    // The preview of a video that is being sent
    function setPreview(txnId, path) {
        var i = indexOfUnsent(txnId);
        if (i < 0) return;
        Rows.list[i].picture = path;
        Rows.list[i].hasPicture = true;
        show(i);
    }

    // Someone read everything up to this message
    function readUpTo(eventId) {
        var from = indexOf(eventId);
        if (from < 0) return;
        for (var i = from; i < Rows.list.length; i++) {
            if (!Rows.list[i].isOwn || Rows.list[i].status !== 1) continue;
            Rows.list[i].status = 2;
            show(i);
        }
    }

    function mediaReady(mxc, path) {
        for (var i = 0; i < Rows.list.length; i++) {
            var row = Rows.list[i];
            if (!row.sender) continue;
            var changed = row.facesWaiting.indexOf(mxc + " ") >= 0 && setReaders(row);
            if (row.faceUrl === mxc && row.facePath !== path) {
                row.facePath = path;
                changed = true;
            }
            if (row.thumbUrl === mxc) {
                row.picture = path;
                row.hasPicture = true;
                changed = true;
            }
            if (row.mediaUrl === mxc) {
                if (row.kind === "image") setPhoto(row);
                else if (row.kind === "audio") row.audioPath = path;
                else if (row.loading) {
                    row.loading = false;
                    accountService.openFile(path, row.body);
                }
                changed = true;
            }
            if (changed) show(i);
        }
    }

    // A smaller copy was made
    function pictureReady(mxc) {
        for (var i = 0; i < Rows.list.length; i++) {
            var row = Rows.list[i];
            if (!row.sender) continue;
            var changed = row.facesWaiting.indexOf(mxc + " ") >= 0 && setReaders(row);
            if (row.kind === "image" && row.mediaUrl === mxc) {
                setPhoto(row);
                changed = true;
            }
            if (changed) show(i);
        }
    }

    // Returns true if the user was waiting for it
    function mediaFailed(mxc) {
        var waited = false;
        for (var i = 0; i < Rows.list.length; i++) {
            var row = Rows.list[i];
            if (!row.sender || row.mediaUrl !== mxc) continue;
            // Not blurred for good, as if it were still loading
            if (row.kind === "image" && !row.hasPicture) row.picture = "";
            if (row.loading) waited = true;
            row.loading = false;
            show(i);
        }
        return waited;
    }
}
