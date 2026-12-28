import bb.cascades 1.0
import bb.cascades.pickers 1.0
import bb.system 1.0

TabbedPane {
    id: rootPane
    showTabsOnActionBar: false

    property bool isNewLogin: false
    property variant activeFileRequester: null

    // Tighter spacing, so that more fits on a phone with a small square screen. The
    // text keeps its size.
    property bool compact: smallScreen

    // Messages on cards (the Native style), or in bubbles
    property bool nativeStyle: !chatBackground.modern

    // Global signal relay to ensure availability in components
    signal matrixApiMediaDownloaded(string mxc, string localPath)

    // Follow the phone's bright or dark theme
    property bool dark: Application.themeSupport.theme.colorTheme.style === VisualStyle.Dark

    // Chat background colors: name, on a bright theme, on a dark theme
    property variant wallColors: [
        ["default",  "#E9EDF1", "#15191E"],
        ["sage",     "#D5E5D9", "#1B2A22"],
        ["teal",     "#CBE7E4", "#112E2D"],
        ["sky",      "#D3E4F4", "#16253A"],
        ["lavender", "#E0DAF2", "#261F38"],
        ["rose",     "#F4DADF", "#351C24"],
        ["sand",     "#F0E4CC", "#2E2618"],
        ["contrast", "#BCC6CF", "#000000"]
    ]

    function wallColor(name, onDark) {
        // The background of the Native style is a plain grey
        if (nativeStyle && (name === "" || name === "default" || name === "photo")) return onDark ? "#1A1A1A" : "#DADADA";
        for (var i = 0; i < wallColors.length; i++) {
            if (wallColors[i][0] === name) return wallColors[i][onDark ? 2 : 1];
        }
        return wallColors[0][onDark ? 2 : 1];
    }

    // The color of buttons, tabs and our own bubbles, and the images that have it
    property string accent: chatBackground.accent
    property string art: "asset:///images/themes/" + chatBackground.theme + "/"

    // alpha: two hex digits
    function accentTint(alpha) {
        return "#" + alpha + accent.substring(1);
    }

    // The style for text with emoji, in the font that was chosen
    property variant emojiStyle: googleEmoji.style
    property variant twemoji: null

    function showEmojiFont() {
        var font = chatBackground.emojiFont;
        if (font === "twemoji") {
            if (!twemoji) {
                var second = twemojiDef.createObject();
                emojiFonts.add(second); // something has to own it
                twemoji = second;
            }
            emojiStyle = twemoji.style;
        } else {
            emojiStyle = googleEmoji.style;
        }
    }

    // The color behind the messages, and how strongly it covers a photo. The
    // further the photo is from the theme's brightness, the stronger.
    property variant wall: Color.create(wallColor(chatBackground.choice, dark))
    property real photoDimming: 0.25 + 0.45 * (dark ? chatBackground.brightness : 1 - chatBackground.brightness)

    // The chat page that is open, if any. There is only ever one.
    property variant openChat: null

    // When a message was sent, for the room list
    function listTime(time) {
        if (time <= 0) return "";
        var d = new Date(time);
        var now = new Date();
        var midnight = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime();
        if (time >= midnight) {
            var m = d.getMinutes();
            return ((d.getHours() % 12) || 12) + ":" + (m < 10 ? "0" : "") + m + (d.getHours() >= 12 ? qsTr(" PM") : qsTr(" AM"));
        }
        if (time >= midnight - 86400000) return qsTr("Yesterday");
        if (time >= midnight - 6 * 86400000) return [qsTr("Sun"), qsTr("Mon"), qsTr("Tue"), qsTr("Wed"), qsTr("Thu"), qsTr("Fri"), qsTr("Sat")][d.getDay()];
        var text = d.getDate() + " " + [qsTr("Jan"), qsTr("Feb"), qsTr("Mar"), qsTr("Apr"), qsTr("May"), qsTr("Jun"), qsTr("Jul"), qsTr("Aug"), qsTr("Sep"), qsTr("Oct"), qsTr("Nov"), qsTr("Dec")][d.getMonth()];
        return d.getFullYear() === now.getFullYear() ? text : text + " " + d.getFullYear();
    }

    // The second line of a room in the list, e.g. "You: Photo"
    function previewText(room) {
        if (room.draft) return qsTr("Draft: %1").arg(room.draft.replace(/\s+/g, " ").substring(0, 120));
        if (!room.lastTime) return "";
        var text = room.lastType === "m.image" ? qsTr("Photo")
                 : room.lastType === "m.video" ? qsTr("Video")
                 : room.lastType === "m.file" ? qsTr("File: %1").arg(room.lastBody.split("\n")[0])
                 : room.lastType === "m.audio" ? qsTr("Voice message")
                 : room.lastBody.replace(/\s+/g, " ").substring(0, 120);
        if (room.lastSender === matrixApi.userId) return qsTr("You: %1").arg(text);
        if (!matrixApi.isGroupChat(room.roomId)) return text;
        return matrixApi.memberName(room.roomId, room.lastSender) + ": " + text;
    }

    // The space whose chats the Rooms tab shows, or empty for all rooms
    property string spaceId: ""

    function chooseSpace(id) {
        spaceId = id;
        pushRoomList(matrixApi.loadRooms());
    }

    // Show the rooms in both lists: chats with one other person under DMs, and
    // everything else under Rooms. A space shows all of its chats under Rooms.
    function pushRoomList(rooms) {
        var started = Date.now();
        console.log("QML: pushRoomList count=" + rooms.length);
        var firstTime = dmPane.at(0).objectName === "initialPage" && roomsPane.at(0).objectName === "initialPage";
        var dms = [];
        var others = [];
        var spaces = matrixApi.loadSpaces();
        // We may have left the space
        if (spaceId !== "" && !matrixApi.isSpace(spaceId)) spaceId = "";
        var inSpace = spaceId !== "" ? matrixApi.spaceRooms(spaceId) : null;
        for (var i = 0; i < rooms.length; i++) {
            var direct = matrixApi.isDirectChat(rooms[i].roomId);
            if (direct) dms.push(rooms[i]);
            if (inSpace ? inSpace[rooms[i].roomId] === true : !direct) others.push(rooms[i]);
        }
        showList(dmPane, true, qsTr("Direct Messages"), matrixApi.usesPins ? qsTr("No direct messages yet. Tap New DM and enter a friend's PIN.")
                                                                     : qsTr("No direct messages yet. Tap New DM to write to someone."), dms);
        showList(roomsPane, false, qsTr("Rooms"), inSpace ? qsTr("You are not in any rooms of this space yet")
                                                    : qsTr("No rooms yet. Join one, or make your own in the menu."), others).fillSpaces(spaces);
        if (firstTime && dms.length === 0 && others.length > 0) rootPane.activeTab = roomsTab;
        showInvites();
        matrixApi.addToLog("Timing: list of " + rooms.length + " rooms in " + (Date.now() - started) + " ms");
        openRequestedRoom();
    }

    function showInvites() {
        var all = matrixApi.loadInvites();
        var direct = [];
        var others = [];
        for (var i = 0; i < all.length; i++) {
            if (all[i].direct) direct.push(all[i]);
            else others.push(all[i]);
        }
        setInvites(dmPane, direct);
        setInvites(roomsPane, others);
        inviteCounts = [direct.length, others.length];
        updateTabCounts();
    }

    property variant inviteCounts: [0, 0]

    // Chats with something new, plus invites
    function updateTabCounts() {
        var unread = matrixApi.unreadChats();
        dmTab.unreadContentCount = unread.direct + inviteCounts[0];
        roomsTab.unreadContentCount = unread.rooms + inviteCounts[1];
    }

    function setInvites(pane, invites) {
        for (var i = 0; i < pane.count(); i++) {
            if (pane.at(i).objectName === "roomListPageInstance") pane.at(i).invites = invites;
        }
    }

    function showList(pane, people, title, emptyText, rooms) {
        var list = null;
        for (var i = 0; i < pane.count(); i++) {
            if (pane.at(i).objectName === "roomListPageInstance") list = pane.at(i);
        }
        if (list === null) {
            list = roomListPageDef.createObject();
            list.objectName = "roomListPageInstance";
            list.nav = pane;
            list.heading = title;
            list.emptyText = emptyText;
            list.people = people;
            // Below the loading and encryption setup pages, which then go away. Pushed on top of
            // them, it counts as a page to go back from, and has no button for the tab menu.
            pane.insert(0, list);
            while (pane.count() > 1) pane.pop();
        } else {
            // The list is already there, below the encryption setup pages
            while (pane.count() > 1 && (pane.top.objectName === "encryptionSetupPage" ||
                                        pane.top.objectName === "keyBackupPage")) {
                pane.pop();
            }
        }
        list.emptyText = emptyText;
        list.rooms = rooms;
        return list;
    }

    function openRoom(pane, room) {
        var started = Date.now();
        var page = chatPageDef.createObject();
        page.roomId = room.roomId;
        page.roomName = room.displayName;
        page.avatarUrl = room.avatarUrl || "";
        page.nav = pane;
        page.openedAt = started;
        page.unreadBefore = matrixApi.unreadCount(room.roomId); // opening it marks them as read
        openChat = page;
        matrixApi.setCurrentRoom(room.roomId);
        pane.push(page);
        page.shouldPopulate = true;
    }

    // A thread is a chat page of its own, on top of the chat it belongs to
    function openThread(chat, rootId) {
        var page = chatPageDef.createObject();
        page.roomId = chat.roomId;
        page.roomName = chat.roomName;
        page.avatarUrl = chat.avatarUrl;
        page.nav = chat.nav;
        page.parentPage = chat;
        page.threadId = rootId;
        chat.threadSeen(rootId);
        openChat = page;
        chat.nav.push(page);
        page.showThread();
    }

    // A message that isn't loaded in the chat, with what was written around it
    function openAround(chat, eventId) {
        var page = chatPageDef.createObject();
        page.roomId = chat.roomId;
        page.roomName = chat.roomName;
        page.avatarUrl = chat.avatarUrl;
        page.nav = chat.nav;
        page.parentPage = chat;
        page.aroundId = eventId;
        openChat = page;
        chat.nav.push(page);
        page.showAround();
    }

    // Into the message box of a chat that was opened. Not on phones without keys, where the
    // keyboard would cover half of it.
    function startWriting(page) {
        if (hasKeys && page && page.objectName === "chatPageInstance" && page.aroundId === "" && !page.recording) page.goOnWriting();
    }

    function closeChat() {
        while (openChat) openChat.goBack();
    }

    // Open a room from anywhere in the app
    function goToRoom(roomId) {
        if (openChat && openChat.roomId === roomId) return;
        if (matrixApi.isSpace(roomId)) {
            rootPane.activeTab = roomsTab;
            closeChat();
            chooseSpace(roomId);
            return;
        }
        var room = matrixApi.roomInfo(roomId);
        if (!room.roomId) return;
        var direct = matrixApi.isDirectChat(roomId);
        rootPane.activeTab = direct ? dmTab : roomsTab;
        closeChat();
        openRoom(direct ? dmPane : roomsPane, room);
    }

    // Wait for the lists if the app is only just starting
    function openRequestedRoom() {
        if (dmPane.at(0).objectName !== "roomListPageInstance") return;
        var roomId = accountService.takeRequestedRoom();
        if (roomId !== "") goToRoom(roomId);
    }

    function paneTopChanged(pane) {
        if (!pane.top) return;
        // Chats have a button of their own. With this one, it would show for a moment while
        // the chat slides away and the bar at the bottom comes back.
        pane.backButtonsVisible = pane.count() > 1 && pane.top.objectName !== "roomListPageInstance" &&
                                  pane.top.objectName !== "chatPageInstance";
        if (pane.count() === 1 && pane.top.objectName === "initialPage" && matrixApi.loggedIn) {
            var rooms = matrixApi.loadRooms();
            if (rooms.length > 0) pushRoomList(rooms);
        }
    }

    // After logging out
    function clearPane(pane) {
        for (var i = 0; i < pane.count(); i++) {
            if (pane.at(i).objectName === "roomListPageInstance") {
                pane.at(i).rooms = [];
                pane.at(i).invites = [];
                pane.at(i).fillSpaces([]);
            }
        }
        while (pane.count() > 1) pane.pop();
    }

    onCreationCompleted: {
        console.log("QML: rootPane.onCreationCompleted hasSavedSession=" + matrixApi.hasSavedSession);
        matrixApi.roomsReceived.connect(function(rooms) {
            console.log("QML: roomsReceived count=" + rooms.length);
            if (rootPane.isNewLogin) {
                rootPane.isNewLogin = false;
                var setupPage = encryptionSetupPageDef.createObject();
                setupPage.rooms = rooms;
                rootPane.activeTab = dmTab;
                dmPane.push(setupPage);
            } else {
                rootPane.pushRoomList(rooms);
            }
            // Also after a start, if the app was closed on the way
            if (matrixApi.recoveryPending) newKeyPage.show();
        });
        
        matrixApi.loggedInChanged.connect(function() {
            if (matrixApi.loggedIn) {
                loginSheet.close();
                signUpSheet.close();
                pinSheet.close();
                startSheet.close();
            }
            fillAccounts();
        });

        accountService.unreadChanged.connect(function() {
            if (accountsPage) accountsPage.showUnread();
            showSwitchUnread();
        });
        accountService.waited.connect(function(what) {
            if (what === "switch account") switchTapped();
        });
        matrixApi.accountSwitching.connect(function(userId) {
            pickDialog.close();
            switchLabel.text = qsTr("Switching to %1...").arg(userId);
            switchDialog.open();
        });
        matrixApi.accountSwitchDone.connect(function(success) { switchDialog.close(); });

        // Switched to another account, or logged out
        matrixApi.accountChanged.connect(function() {
            closeChat();
            profileSheet.close();
            personSheet.close();
            readersSheet.close();
            statusSheet.close();
            personPage.waiting = false;
            newKeySheet.close();
            rootPane.isNewLogin = false;
            rootPane.spaceId = "";
            clearPane(dmPane);
            clearPane(roomsPane);
            // The other pages have settings of the account before
            if (settingsPane.count() > 1 && settingsPane.top.objectName !== "accountsPage") settingsPane.pop();
            dmTab.unreadContentCount = 0;
            roomsTab.unreadContentCount = 0;
            startAccount();
            contactsPage.fill();
        });
        matrixApi.messageWarningsChanged.connect(function() {
            if (personPage.userId !== "") personPage.devices = matrixApi.deviceText(personPage.userId);
        });
        phoneBook.saved.connect(function(name) {
            personPage.phoneName = phoneBook.nameOf(personPage.userId);
            sendFailedToast.body = qsTr("Saved in the phone's contacts as %1.").arg(name);
            sendFailedToast.show();
        });
        phoneBook.failed.connect(function(message) {
            sendFailedToast.body = message;
            sendFailedToast.show();
        });
        matrixApi.statusChanged.connect(function(userId) {
            if (userId !== personPage.userId) return;
            personPage.status = matrixApi.statusMessage(userId);
            personPage.pronouns = matrixApi.pronouns(userId);
            personPage.timeZone = matrixApi.timeZoneName(userId);
            personPage.refreshLocalTime();
        });

        matrixApi.roomListChanged.connect(function() {
            // After accepting an invite, who else is in the chat is only known once it is open
            if (openChat) openChat.canCall = matrixApi.isDirectChat(openChat.roomId);
            // Not while the encryption setup is showing; it loads the list itself
            if (dmPane.top.objectName === "encryptionSetupPage" || dmPane.top.objectName === "keyBackupPage") return;
            // A room we just joined can turn out to be a space
            if (openChat && matrixApi.isSpace(openChat.roomId)) {
                rootPane.spaceId = openChat.roomId;
                closeChat();
            }
            rootPane.pushRoomList(matrixApi.loadRooms());
        });

        matrixApi.callMembersChanged.connect(function(roomId) {
            if (openChat && openChat.roomId === roomId) openChat.inCall = matrixApi.callPeople(roomId);
        });

        matrixApi.invitesChanged.connect(rootPane.showInvites);
        matrixApi.roomPreviewChanged.connect(function(roomId) { rootPane.updateTabCounts(); });
        matrixApi.roomRead.connect(function(roomId) { rootPane.updateTabCounts(); });
        matrixApi.inviteFailed.connect(function(message) {
            sendFailedToast.body = message;
            sendFailedToast.show();
        });

        matrixApi.roomLeft.connect(function(roomId) {
            if (roomId === detailsPage.roomId) {
                membersSheet.close();
                searchSheet.close();
                detailsSheet.close();
            }
            if (roomId === pinsPage.roomId) pinsSheet.close();
            if (roomId === readersPage.roomId) readersSheet.close();
            if (openChat && openChat.roomId === roomId) closeChat();
        });
        matrixApi.actionFailed.connect(function(message) {
            sendFailedToast.body = message;
            sendFailedToast.show();
        });
        matrixApi.noticed.connect(function(message) {
            sendFailedToast.body = message;
            sendFailedToast.show();
        });
        matrixApi.keysUnreadable.connect(function() { keysDialog.show(); });
        matrixApi.blockedChanged.connect(function() {
            blockedPage.fill();
            contactsPage.fill();
            detailsPage.blocked = matrixApi.isBlocked(detailsPage.partnerId);
            personPage.blocked = matrixApi.isBlocked(personPage.userId);
        });
        matrixApi.memberNameChanged.connect(function(roomId, userId) {
            if (userId === personPage.userId && roomId === personPage.roomId) personPage.showLook();
            if (roomId === readersPage.roomId) readersPage.showPerson(userId, "");
        });
        matrixApi.mediaDownloaded.connect(function(mxc, localPath) {
            if (personPage.faceUrl !== "" && mxc === personPage.faceUrl) personPage.showFace(localPath);
            if (readersPage.roomId !== "") readersPage.showPerson("", mxc);
        });
        matrixApi.pictureReady.connect(function(mxc) {
            if (readersPage.roomId !== "") readersPage.showPerson("", mxc);
        });
        matrixApi.readersChanged.connect(function(roomId) { readersPage.refresh(roomId); });
        matrixApi.leaveFailed.connect(function(message) {
            sendFailedToast.body = message;
            sendFailedToast.show();
        });

        matrixApi.newChatReady.connect(function(roomId) {
            newChatPage.busy = false;
            newChatSheet.close();
            newRoomPage.busy = false;
            newRoomSheet.close();
            browsePage.joining = false;
            browseSheet.close();
            personPage.waiting = false;
            replacedDialog.waiting = false;
            personSheet.close();
            readersSheet.close();
            membersSheet.close();
            detailsSheet.close();
            rootPane.goToRoom(roomId);
        });
        // A notification was tapped
        accountService.roomRequested.connect(rootPane.openRequestedRoom);
        matrixApi.newChatFailed.connect(function(message) {
            newChatPage.busy = false;
            newChatStatus.text = message;
            newRoomPage.busy = false;
            newRoomStatus.text = message;
            browsePage.joining = false;
            browseStatus.text = message;
            if (personPage.waiting || replacedDialog.waiting) {
                personPage.waiting = false;
                replacedDialog.waiting = false;
                sendFailedToast.body = message;
                sendFailedToast.show();
            }
        });
        matrixApi.roomDetailsLoaded.connect(function(roomId, details) {
            if (roomId === detailsPage.roomId) detailsPage.fill(details);
        });
        matrixApi.notificationsChanged.connect(function(roomId) { detailsPage.showMode(); });
        matrixApi.pinsChanged.connect(function(roomId) { pinsPage.refresh(roomId); });
        matrixApi.messageLoaded.connect(function(roomId, eventId) { pinsPage.refresh(roomId); });
        matrixApi.messageChanged.connect(function(roomId, eventId) { pinsPage.refresh(roomId); });
        matrixApi.searchExtended.connect(function(roomId, more, since, problem) {
            if (roomId === searchPage.roomId) searchPage.extended(more, since, problem);
        });
        matrixApi.invited.connect(function(roomId, userId) {
            sendFailedToast.body = qsTr("Invited %1.").arg(userId);
            sendFailedToast.show();
            if (roomId === detailsPage.roomId) matrixApi.loadRoomDetails(roomId);
        });
        matrixApi.spaceBrowsed.connect(function(rooms, message) {
            browsePage.loading = false;
            browseStatus.text = message;
            browseModel.clear();
            for (var i = 0; i < rooms.length; i++) browseModel.append(rooms[i]);
        });
        matrixApi.signUpFailed.connect(function(message) { signUpPage.problem = message; });
        matrixApi.recoveryCreated.connect(function() {
            // Asked for here, as a start of the app loads the key without telling the pages
            newKeyPage.key = matrixApi.recoveryKey;
            newKeyPage.state = "ready";
        });
        matrixApi.recoveryFailed.connect(function(message) {
            newKeyPage.problem = message;
            newKeyPage.state = "failed";
        });
        matrixApi.signUpChecked.connect(function(state) { pinPage.signUp = state; });
        matrixApi.personFound.connect(function(userId, name) { newRoomPage.found(userId, name); });
        matrixApi.personNotFound.connect(function(message) {
            newRoomPage.looking = false;
            newRoomStatus.text = message;
        });
        matrixApi.searchFinished.connect(function(results, message) {
            if (newRoomPage.looking) {
                newRoomPage.looking = false;
                newRoomStatus.text = message;
                newRoomPage.showResults(results);
                return;
            }
            newChatPage.busy = false;
            newChatStatus.text = message;
            newChatPage.showResults(results);
        });

        matrixApi.mediaDownloaded.connect(rootPane.matrixApiMediaDownloaded);
        accountService.fileSaved.connect(function(message) {
            sendFailedToast.body = message;
            sendFailedToast.show();
        });
        accountService.fileFailed.connect(function(message) {
            sendFailedToast.body = message;
            sendFailedToast.show();
        });

        matrixApi.secureConnectionFailed.connect(function(message) {
            secureConnectionDialog.body = message;
            secureConnectionDialog.show();
        });

        matrixApi.ownDevicesLeftOut.connect(function(names) {
            leftOutDialog.body = qsTr("These devices of your account can't read new messages that you send from this phone, because they are not verified:\n\n%1\n\nIf one is yours, verify it in its own app. If you reset your encryption, verify this phone again in Settings, Security.\n\nIf you don't know one, log it out from another app and change your password.").arg(names);
            leftOutDialog.show();
        });

        matrixApi.deviceVerifyFinished.connect(function(success, message) {
            verifyResultDialog.body = message;
            verifyResultDialog.show();
        });

        matrixApi.keyRestoreFinished.connect(function(success, message) {
            recoveryPage.busy = false;
            if (!success) {
                recoveryStatus.text = message;
                return;
            }
            recoverySheet.close();
            if (dmPane.top.objectName === "encryptionSetupPage") {
                rootPane.pushRoomList(dmPane.top.rooms);
            }
            backupResultDialog.body = message;
            backupResultDialog.show();
        });

        verification.changed.connect(rootPane.showVerification);

        startAccount();
    }

    function verifyWithDevice() {
        matrixApi.verifyWithDevice();
        verificationSheet.open();
    }

    function showVerification() {
        var state = verification.state;
        verifyMessage.text = verification.message;
        verifyBusy.visible = state === "working";
        verifyNumbers.text = verification.numbers;
        verifyRow1.removeAll();
        verifyRow2.removeAll();
        var emoji = verification.emoji;
        for (var i = 0; i < emoji.length; i++) {
            var cell = verifyEmojiDef.createObject();
            cell.emoji = emoji[i].emoji;
            cell.name = emoji[i].name;
            if (i < 4) verifyRow1.add(cell);
            else verifyRow2.add(cell);
        }
        verifyChoice.visible = state === "incoming" || state === "compare";
        verifyYes.text = state === "compare" ? qsTr("They match") : qsTr("Accept");
        verifyNo.text = state === "compare" ? qsTr("No match") : qsTr("Decline");
        verifyClose.title = state === "done" || state === "failed" || state === "idle" ? qsTr("Close") : qsTr("Cancel");
        if (state === "incoming") verificationSheet.open();
        else if (state === "idle") verificationSheet.close(); // withdrawn, or answered elsewhere
    }

    // Show the account in use, or let someone log in
    function startAccount() {
        if (matrixApi.hasSavedSession) {
            loginSheet.close();
            signUpSheet.close();
            pinSheet.close();
            startSheet.close();
            matrixApi.restoreSession();
        } else {
            usernameField.text = "";
            passwordField.text = "";
            var others = matrixApi.accounts().length > 0;
            startPage.others = others;
            // The start page follows when the welcome pages are closed
            if (!others && !accountService.welcomeSeen()) welcomeSheet.open();
            else startSheet.open();
        }
        fillAccounts();
    }

    property int accountCount: 0

    // The text of a message as HTML if it has links or formatting, or else an empty text
    function messageHtml(text, formatted) {
        if (text === "" || text === matrixApi.pingText()) return "";
        return (formatted !== "" ? richHtml(formatted) : "") || linkHtml(text);
    }

    function linkHtml(text) {
        if (!/:\/\/|www\.|matrix:/i.test(text)) return "";
        var html = linkText(text);
        return html.indexOf("<a ") >= 0 ? "<html>" + html + "</html>" : "";
    }

    // Makes links of addresses. Everything that was written is escaped, so only the links
    // made here count.
    function linkText(text) {
        var links = /(?:https?:\/\/|www\.|matrix:(?:u|r|roomid)\/)[^\s<>\x22\u201C\u201D]+/gi;
        links.lastIndex = 0;
        var html = "", done = 0, found;
        while ((found = links.exec(text)) !== null) {
            if (found.index > 0 && /[\w@.\/-]/.test(text.charAt(found.index - 1))) continue;
            var link = found[0];
            if (link.length > 2000) continue;
            // What ends the sentence isn't part of the link
            for (;;) {
                var last = link.charAt(link.length - 1);
                if (/[.,;:!?*\x27\u2019\u2026]/.test(last) ||
                    (last === ")" && link.split(")").length > link.split("(").length) ||
                    (last === "]" && link.split("]").length > link.split("[").length))
                    link = link.substring(0, link.length - 1);
                else break;
            }
            if (/^(https?:\/*|www|matrix:\w*\/?)$/i.test(link)) continue;
            html += escapeHtml(text.substring(done, found.index)) + "<a href=\"" +
                    (/^www/i.test(link) ? "http://" : "") + escapeHtml(link) + "\">" + escapeHtml(link) + "</a>";
            done = found.index + link.length;
        }
        return html + escapeHtml(text.substring(done));
    }

    function decodeHtml(text) {
        var names = { amp: "&", lt: "<", gt: ">", quot: "\"", apos: "'", nbsp: "\u00A0", hellip: "\u2026",
                      mdash: "\u2014", ndash: "\u2013" };
        return text.replace(/&(#x[0-9a-f]{1,6}|#[0-9]{1,7}|[a-z]+);/gi, function(all, name) {
            if (name.charAt(0) !== "#") return names.hasOwnProperty(name.toLowerCase()) ? names[name.toLowerCase()] : all;
            var code = /^#x/i.test(name) ? parseInt(name.substring(2), 16) : parseInt(name.substring(1), 10);
            if (code < 0x10000) return String.fromCharCode(code);
            if (code > 0x10FFFF) return "";
            code -= 0x10000;
            return String.fromCharCode(0xD800 + (code >> 10), 0xDC00 + (code & 0x3FF));
        });
    }

    function htmlAttribute(tag, name) {
        var found = new RegExp("\\s" + name + "\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)')", "i").exec(tag);
        return found ? decodeHtml(found[1] || found[2] || "") : "";
    }

    // Without the parts between these. Not with a regular expression, which can take very
    // long if someone sends thousands of beginnings.
    function cutOut(text, from, to) {
        var lower = text.toLowerCase(), result = "", done = 0;
        for (var at = lower.indexOf(from); at >= 0; at = lower.indexOf(from, done)) {
            var end = lower.indexOf(to, at);
            if (end < 0) break;
            result += text.substring(done, at);
            done = end + to.length;
        }
        return result + text.substring(done);
    }

    // Makes HTML that a label can show from the HTML of a message. Nothing is passed on as
    // it is: the few tags in the result are all written here, and the texts are escaped.
    function richHtml(source) {
        if (source.length > 30000) return "";
        source = cutOut(cutOut(source, "<mx-reply>", "</mx-reply>"), "<!--", "-->");
        source = cutOut(cutOut(source, "<script", "</script>"), "<style", "</style>");
        var mono = "<span style=\"font-family:monospace\">";
        var inline = { b: "<strong>", strong: "<strong>", i: "<em>", em: "<em>",
                       u: "<span style=\"text-decoration:underline\">", ins: "<span style=\"text-decoration:underline\">",
                       s: "<span style=\"text-decoration:line-through\">", del: "<span style=\"text-decoration:line-through\">",
                       strike: "<span style=\"text-decoration:line-through\">", code: mono, tt: mono, kbd: mono, pre: mono };
        var out = "", started = false, breaks = 0, bullet = "", open = [], lists = [];
        var quotes = 0, pre = 0, code = 0, link = null;

        function emit(html) {
            if (!started || breaks > 0) {
                for (var i = 0; started && i < breaks && i < 3; i++) out += "<br/>";
                for (var k = 0; k < quotes && k < 5; k++) out += "\u2502 ";
            }
            out += bullet + html;
            bullet = "";
            breaks = 0;
            started = true;
        }
        function block(lines) {
            if (started && bullet === "") breaks = Math.max(breaks, lists.length > 0 ? 1 : lines);
        }
        function closeLast() {
            var last = open.pop();
            out += last.end;
            if (last.mono) code--;
            if (last.tag !== "a" || !link) return;
            // A link that says it goes somewhere else shows where it goes
            var says = /(?:https?:\/\/|www\.)([^\s\/?#:]+)/i.exec(link.text) || /^\s*([\w-]+(?:\.[\w-]+)+)/.exec(link.text);
            var goes = /^https?:\/\/(?:[^\/?#]*@)?([^\/?#:]+)/i.exec(link.href);
            if (says && goes && says[1].toLowerCase().replace(/^www\./, "") !== goes[1].toLowerCase().replace(/^www\./, ""))
                out += escapeHtml(" (" + goes[1] + ")");
            link = null;
        }
        function close(tag) {
            var at = open.length - 1;
            while (at >= 0 && open[at].tag !== tag) at--;
            while (at >= 0 && open.length > at) closeLast();
        }

        var tokens = source.match(/<\/?[a-z][^<>]*>|[^<]+|</gi) || [];
        for (var t = 0; t < tokens.length; t++) {
            var token = tokens[t];
            var tagged = /^<(\/?)([a-z][a-z0-9-]*)/i.exec(token);
            if (!tagged) {
                var text = decodeHtml(token);
                if (pre > 0) {
                    var lines = text.replace(/\r/g, "").split("\n");
                    for (var n = 0; n < lines.length; n++) {
                        if (n > 0 && started) breaks++;
                        if (lines[n] !== "") emit(escapeHtml(lines[n]).replace(/^ /, "\u00A0"));
                    }
                    continue;
                }
                text = text.replace(/[ \t\r\n]+/g, " ");
                if (!started || breaks > 0 || bullet !== "") text = text.replace(/^ /, "");
                if (text === "") continue;
                if (link) link.text += text;
                emit(link || code > 0 ? escapeHtml(text) : linkText(text));
                continue;
            }
            var ends = tagged[1] === "/", tag = tagged[2].toLowerCase();
            var heading = /^h[1-6]$/.test(tag);
            if (tag === "br") {
                if (started) breaks++;
            } else if (tag === "hr") {
                block(1);
                emit("\u2014\u2014\u2014");
                block(1);
            } else if (tag === "img") {
                var alt = htmlAttribute(token, "alt") || htmlAttribute(token, "title");
                if (alt !== "") emit(escapeHtml(alt));
            } else if (tag === "a") {
                if (ends) {
                    close("a");
                } else if (!link) {
                    var href = htmlAttribute(token, "href");
                    if (!/^(https?:\/\/|matrix:|mailto:)/i.test(href)) continue;
                    emit("");
                    out += "<a href=\"" + escapeHtml(href.replace(/\s/g, "")) + "\">";
                    open.push({ tag: "a", end: "</a>" });
                    link = { href: href, text: "" };
                }
            } else if (inline.hasOwnProperty(tag) || heading) {
                if (tag === "pre" || heading) block(tag === "pre" ? 1 : 2);
                if (ends) {
                    close(tag);
                    if (tag === "pre" && pre > 0) pre--;
                } else if (open.length < 30) {
                    var start = heading ? "<strong>" : inline[tag];
                    emit("");
                    out += start;
                    open.push({ tag: tag, end: start.indexOf("<span") === 0 ? "</span>" : "</" + start.substring(1),
                                mono: start === mono });
                    if (start === mono) code++;
                    if (tag === "pre") pre++;
                }
                if (ends && (tag === "pre" || heading)) block(1);
            } else if (tag === "blockquote") {
                block(1);
                quotes = Math.max(0, quotes + (ends ? -1 : 1));
            } else if (tag === "ul" || tag === "ol") {
                block(1);
                if (ends) lists.pop();
                else lists.push(tag === "ol" ? (parseInt(htmlAttribute(token, "start"), 10) || 1) : 0);
            } else if (tag === "li") {
                block(1);
                if (ends) continue;
                bullet = "";
                for (var d = 1; d < lists.length && d < 6; d++) bullet += "\u00A0\u00A0\u00A0";
                var number = lists.length > 0 ? lists[lists.length - 1] : 0;
                bullet += number > 0 ? number + ". " : "\u2022 ";
                if (number > 0) lists[lists.length - 1] = number + 1;
            } else if (tag === "p") {
                block(2);
            } else if (tag === "div" || tag === "tr" || tag === "table" || tag === "summary" || tag === "details") {
                block(1);
            } else if (tag === "td" || tag === "th") {
                if (ends) emit(" ");
            } else if (tag === "span" && !ends && /\sdata-mx-spoiler/i.test(token)) {
                emit(qsTr("[spoiler] "));
            }
        }
        while (open.length > 0) closeLast();
        return started ? "<html>" + out + "</html>" : "";
    }

    // The HTML for a text that was written with **bold**, *italic*, ~~struck out~~, `code`,
    // lists, quotes or headings, or an empty text if there is nothing of it
    function markdownHtml(text) {
        var used = false;

        function escape(part) {
            return part.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/\x22/g, "&quot;");
        }
        function inline(part) {
            var marks = new RegExp("(`+)([\\s\\S]*?[^`])\\1(?!`)" +                             // 1, 2: code
                                   "|\\[([^\\]\\n]+)\\]\\((https?:\\/\\/[^\\s)<>\"]+)\\)" +          // 3, 4: link
                                   "|(?:https?:\\/\\/|www\\.|matrix:(?:u|r|roomid)\\/)[^\\s<>\"]+" + // an address stays as it is
                                   "|\\*\\*(?=\\S)([\\s\\S]*?\\S)\\*\\*" +                           // 5: bold
                                   "|~~(?=\\S)([\\s\\S]*?\\S)~~" +                                   // 6: struck out
                                   "|__(?=\\S)([\\s\\S]*?\\S)__(?!\\w)" +                            // 7: bold
                                   "|\\*(?=[^\\s*])([^*\\n]*?[^\\s*])\\*(?![\\w*])" +                // 8: italic
                                   "|_(?=[^\\s_])([^\\n]*?[^\\s_])_(?!\\w)", "g");                   // 9: italic
            var html = "", done = 0, found;
            while ((found = marks.exec(part)) !== null) {
                var before = found.index > 0 ? part.charAt(found.index - 1) : "";
                var whole = found[7] || found[8] || found[9];
                if (before === "\\" || (whole && /[\w*]/.test(before))) {
                    marks.lastIndex = found.index + 1;
                    continue;
                }
                var made = "";
                if (found[1]) made = "<code>" + escape(found[2]) + "</code>";
                else if (found[3]) made = "<a href=\"" + escape(found[4]) + "\">" + escape(found[3]) + "</a>";
                else if (found[5] || found[7]) made = "<strong>" + inline(found[5] || found[7]) + "</strong>";
                else if (found[6]) made = "<del>" + inline(found[6]) + "</del>";
                else if (whole) made = "<em>" + inline(whole) + "</em>";
                else continue;
                used = true;
                html += escape(part.substring(done, found.index)) + made;
                done = found.index + found[0].length;
            }
            return html + escape(part.substring(done));
        }

        var html = "", plain = [], list = "", quote = [];
        function endPlain() {
            if (plain.length > 0) html += "<p>" + inline(plain.join("\n")).replace(/\n/g, "<br>") + "</p>";
            plain = [];
        }
        function endOthers() {
            if (list !== "") html += "</" + list + ">";
            list = "";
            if (quote.length > 0) html += "<blockquote>" + inline(quote.join("\n")).replace(/\n/g, "<br>") + "</blockquote>";
            quote = [];
        }

        var lines = text.split("\n");
        for (var i = 0; i < lines.length; i++) {
            var line = lines[i], found;
            if (/^```/.test(line)) {
                var end = i + 1;
                while (end < lines.length && !/^```\s*$/.test(lines[end])) end++;
                if (end < lines.length) {
                    endPlain();
                    endOthers();
                    used = true;
                    html += "<pre><code>" + escape(lines.slice(i + 1, end).join("\n")) + "\n</code></pre>";
                    i = end;
                    continue;
                }
            }
            if ((found = /^(#{1,6}) +(\S.*)$/.exec(line)) !== null) {
                endPlain();
                endOthers();
                used = true;
                html += "<h" + found[1].length + ">" + inline(found[2]) + "</h" + found[1].length + ">";
            } else if ((found = /^> ?(.*)$/.exec(line)) !== null) {
                endPlain();
                if (list !== "") endOthers();
                used = true;
                quote.push(found[1]);
            } else if ((found = /^ {0,3}(?:([-*+])|([0-9]{1,6})[.\x29]) +(\S.*)$/.exec(line)) !== null) {
                endPlain();
                var kind = found[1] ? "ul" : "ol";
                if (list !== kind) {
                    endOthers();
                    html += kind === "ol" && found[2] !== "1" ? "<ol start=\"" + parseInt(found[2], 10) + "\">" : "<" + kind + ">";
                    list = kind;
                }
                used = true;
                html += "<li>" + inline(found[3]) + "</li>";
            } else {
                endOthers();
                plain.push(line);
            }
        }
        endPlain();
        endOthers();
        if (!used) return "";
        // A single paragraph needs no tags around it
        var only = /^<p>([\s\S]*)<\/p>$/.exec(html);
        return only && only[1].indexOf("<p>") < 0 ? only[1] : html;
    }

    function escapeHtml(text) {
        return text.replace(/[\x00-\x08\x0B-\x1F]/g, "").replace(/&/g, "&amp;").replace(/</g, "&lt;")
                   .replace(/>/g, "&gt;").replace(/\x22/g, "&quot;").replace(/\t/g, " ")
                   .replace(/  /g, " \u00A0").replace(/\n/g, "<br/>");
    }

    // The page with the accounts, while it is open
    property variant accountsPage: null

    function fillAccounts() {
        var accounts = matrixApi.accounts();
        accountCount = accounts.length;
        if (accountsPage) accountsPage.fill(accounts);
        showSwitchTab(accounts);
    }

    // Another account, below the tabs. The phone only takes tabs there, so this is one that
    // goes back to the tab before and switches, or asks which one if there are several.
    property variant switchTab: null
    property variant lastTab: dmTab

    function showSwitchTab(accounts) {
        if (accounts.length < 2) {
            if (!switchTab) return;
            var old = switchTab;
            switchTab = null;
            rootPane.remove(old);
            old.destroy();
            return;
        }
        if (!switchTab) {
            var made = switchTabDef.createObject();
            rootPane.add(made);
            switchTab = made;
        }
        var others = otherAccounts(accounts);
        switchTab.description = others.length === 1 ? others[0].userId : qsTr("Choose from %1").arg(accounts.length);
        showSwitchUnread();
    }

    function otherAccounts(accounts) {
        var others = [];
        for (var i = 0; i < accounts.length; i++) {
            if (!accounts[i].current) others.push(accounts[i]);
        }
        return others;
    }

    function showSwitchUnread() {
        if (!switchTab) return;
        var others = otherAccounts(matrixApi.accounts());
        var unread = 0;
        for (var i = 0; i < others.length; i++) unread += accountService.unreadIn(others[i].number);
        switchTab.unreadContentCount = unread;
    }

    onActiveTabChanged: {
        // The app only follows new messages for one chat, so don't leave one open
        // in the other tab
        closeChat();
        if (!rootPane.activeTab) return;
        // Once the phone is done with the tap
        if (rootPane.activeTab.objectName === "switchTab") accountService.wait(10, "switch account");
        else lastTab = rootPane.activeTab;
        if (rootPane.activeTab.objectName === "contactsTab") {
            contactsPage.fill();
            phoneBook.refresh(); // fills it again if there is something new
        }
    }

    function switchTapped() {
        rootPane.activeTab = lastTab;
        var accounts = matrixApi.accounts();
        var others = otherAccounts(accounts);
        if (others.length === 1) matrixApi.requestAccount(others[0].number);
        else if (others.length > 1) {
            fillRows(pickRows, accounts);
            pickDialog.open();
        }
    }

    function fillRows(list, accounts) {
        list.removeAll();
        for (var i = 0; i < accounts.length; i++) {
            var row = accountRowDef.createObject();
            row.number = accounts[i].number;
            row.userId = accounts[i].userId;
            row.current = accounts[i].current;
            row.unread = accountService.unreadIn(row.number);
            list.add(row);
        }
    }

    // One page at a time, also if a row is tapped twice
    function openSettings(def) {
        if (settingsPane.count() > 1) return null;
        var page = def.createObject();
        settingsPane.push(page);
        return page;
    }

    function openAccounts() {
        var page = openSettings(accountsPageDef);
        if (!page) return;
        accountsPage = page;
        fillAccounts();
    }

    Tab {
        id: dmTab
        title: qsTr("DMs")
        imageSource: rootPane.art + "tab_dms.png"
        NavigationPane {
            id: dmPane
            peekEnabled: false
            onPushTransitionEnded: { rootPane.startWriting(page); }
            onPopTransitionEnded: {
                page.destroy();
                rootPane.startWriting(dmPane.top); // a chat, after a thread in it
            }
            onTopChanged: { rootPane.paneTopChanged(dmPane); }

            Page {
                objectName: "initialPage"
                titleBar: TitleBar {
                    title: "Pingberry"
                }
                Container {
                    layout: DockLayout {}
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    Label {
                        text: qsTr("Loading...")
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                    }
                }
            }
        }
    }

    Tab {
        id: roomsTab
        title: qsTr("Rooms")
        imageSource: rootPane.art + "tab_rooms.png"
        NavigationPane {
            id: roomsPane
            peekEnabled: false
            onPushTransitionEnded: { rootPane.startWriting(page); }
            onPopTransitionEnded: {
                page.destroy();
                rootPane.startWriting(roomsPane.top); // a chat, after a thread in it
            }
            onTopChanged: { rootPane.paneTopChanged(roomsPane); }

            Page {
                objectName: "initialPage"
                titleBar: TitleBar {
                    title: "Pingberry"
                }
                Container {
                    layout: DockLayout {}
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    Label {
                        text: qsTr("Loading...")
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                    }
                }
            }
        }
    }

    // The people we have direct chats with, and what they are up to
    Tab {
        id: contactsTab
        objectName: "contactsTab"
        title: qsTr("Contacts")
        imageSource: rootPane.art + "tab_contacts.png"
        Page {
            id: contactsPage
            property string ownName: ""
            property string ownStatus: ""
            property string ownFaceUrl: ""
            property string ownFacePath: ""
            property bool nobody: false

            // Only kept up to date while it is on screen
            function shown() {
                return rootPane.activeTab && rootPane.activeTab.objectName === "contactsTab";
            }

            function fill() {
                if (!shown()) return;
                var people = matrixApi.contacts();
                nobody = people.length === 0;
                contactsModel.clear();
                for (var i = 0; i < people.length; i++) {
                    var person = people[i];
                    person.facePath = person.faceUrl !== "" ? matrixApi.localMediaUrl(person.faceUrl) : "";
                    contactsModel.append(person);
                }
                // Those we have no chat with yet, from the phone's own contacts
                var others = phoneBook.people();
                for (var j = 0; j < others.length; j++) {
                    var known = others[j].userId === matrixApi.userId || matrixApi.isBlocked(others[j].userId);
                    for (var k = 0; k < people.length; k++) {
                        if (people[k].userId === others[j].userId) known = true;
                    }
                    if (known) continue;
                    nobody = false;
                    contactsModel.append({
                        roomId: "", userId: others[j].userId, name: others[j].name, faceUrl: "",
                        facePath: others[j].photo, presence: "", status: qsTr("No chat yet")
                    });
                }
                var roomId = people.length > 0 ? people[0].roomId : "";
                ownName = matrixApi.ownName();
                ownFaceUrl = matrixApi.ownAvatar(roomId);
                ownFacePath = ownFaceUrl !== "" ? matrixApi.localMediaUrl(ownFaceUrl) : "";
                ownStatus = matrixApi.statusMessage(matrixApi.userId);
            }

            // Without a roomId, all of them
            function showPresence(roomId) {
                if (!shown()) return;
                for (var i = 0; i < contactsModel.size(); i++) {
                    var person = contactsModel.value(i);
                    if (person.roomId === "" || (roomId !== "" && person.roomId !== roomId)) continue;
                    var presence = matrixApi.presenceState(person.roomId);
                    var status = matrixApi.statusMessage(person.userId);
                    if (person.presence === presence && person.status === status) continue;
                    person.presence = presence;
                    person.status = status;
                    contactsModel.replace(i, person);
                }
            }

            function showFace(mxc, localPath) {
                if (!shown()) return;
                if (ownFaceUrl !== "" && mxc === ownFaceUrl) ownFacePath = localPath;
                for (var i = 0; i < contactsModel.size(); i++) {
                    var person = contactsModel.value(i);
                    if (person.faceUrl === "" || person.faceUrl !== mxc) continue;
                    person.facePath = localPath;
                    contactsModel.replace(i, person);
                }
            }

            function showName(roomId, userId) {
                if (!shown()) return;
                // Without a roomId, it is what they are called everywhere
                for (var i = 0; i < contactsModel.size(); i++) {
                    var person = contactsModel.value(i);
                    if (person.roomId === "" || person.userId !== userId || (roomId !== "" && person.roomId !== roomId)) continue;
                    var look = matrixApi.contactLook(person.roomId, userId);
                    if (person.name === look.name && person.faceUrl === look.faceUrl) continue;
                    person.name = look.name;
                    person.faceUrl = look.faceUrl;
                    person.facePath = person.faceUrl !== "" ? matrixApi.localMediaUrl(person.faceUrl) : "";
                    contactsModel.replace(i, person);
                }
            }

            titleBar: TitleBar { title: qsTr("Contacts") }
            Container {
                // Our own status
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    leftPadding: 20; rightPadding: 20; topPadding: 12; bottomPadding: 12
                    ImageView {
                        imageSource: contactsPage.ownFacePath !== "" ? contactsPage.ownFacePath : "asset:///images/default_avatar.png"
                        preferredWidth: 96; preferredHeight: 96
                        scalingMethod: ScalingMethod.AspectFill
                        verticalAlignment: VerticalAlignment.Center
                    }
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        verticalAlignment: VerticalAlignment.Center
                        leftMargin: 20
                        Label {
                            text: contactsPage.ownName
                            textFormat: TextFormat.Plain
                            textStyle.base: rootPane.emojiStyle
                            textStyle.fontWeight: FontWeight.Bold
                            bottomMargin: 0
                        }
                        Label {
                            text: contactsPage.ownStatus !== "" ? contactsPage.ownStatus : qsTr("Tap to write a status")
                            textFormat: TextFormat.Plain
                            textStyle.base: rootPane.emojiStyle
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#888888")
                            topMargin: 0
                        }
                    }
                    gestureHandlers: [
                        TapHandler { onTapped: { statusPage.show(); } }
                    ]
                }
                Divider { topMargin: 0; bottomMargin: 0 }
                Label {
                    visible: contactsPage.nobody
                    text: qsTr("People you have direct chats with appear here, and those in the phone's contacts with a Matrix address.")
                    multiline: true
                    horizontalAlignment: HorizontalAlignment.Center
                    textStyle.color: Color.create("#888888")
                }
                ListView {
                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                    layout: GridListLayout {
                        columnCount: 3
                        horizontalCellSpacing: 6
                        verticalCellSpacing: 6
                    }
                    dataModel: ArrayDataModel { id: contactsModel }
                    property variant emojiBase: rootPane.emojiStyle
                    property string pressed: rootPane.accentTint("66")

                    function showProfile(person) {
                        personPage.show(matrixApi.usualLooks ? "" : person.roomId, person.userId, person.name);
                    }

                    listItemComponents: [
                        ListItemComponent {
                            type: ""
                            Container {
                                id: contactItem
                                layout: DockLayout {}
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                contextActions: [
                                    ActionSet {
                                        title: ListItemData.name
                                        ActionItem {
                                            title: qsTr("Profile")
                                            onTriggered: { contactItem.ListItem.view.showProfile(ListItemData); }
                                        }
                                    }
                                ]
                                ImageView {
                                    imageSource: ListItemData.facePath !== "" ? ListItemData.facePath : "asset:///images/default_avatar.png"
                                    scalingMethod: ScalingMethod.AspectFill
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Fill
                                }
                                Container {
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Bottom
                                    background: Color.create("#B3000000") // readable on any picture
                                    leftPadding: 10; rightPadding: 10; topPadding: 4; bottomPadding: 6
                                    Label {
                                        text: ListItemData.name
                                        textFormat: TextFormat.Plain
                                        textStyle.base: contactItem.ListItem.view.emojiBase
                                        textStyle.fontSize: FontSize.XSmall
                                        textStyle.color: Color.White
                                        bottomMargin: 0
                                    }
                                    Label {
                                        visible: ListItemData.status !== ""
                                        text: ListItemData.status
                                        textFormat: TextFormat.Plain
                                        textStyle.base: contactItem.ListItem.view.emojiBase
                                        textStyle.fontSize: FontSize.XXSmall
                                        textStyle.color: Color.create("#D0D6DC")
                                        topMargin: 0
                                    }
                                }
                                Container {
                                    horizontalAlignment: HorizontalAlignment.Right
                                    verticalAlignment: VerticalAlignment.Top
                                    topPadding: 8; rightPadding: 8
                                    ImageView {
                                        visible: ListItemData.presence !== ""
                                        imageSource: "asset:///images/" + (ListItemData.presence === "online" ? "online" : "away") + ".png"
                                        preferredWidth: 28; preferredHeight: 28
                                    }
                                }
                                Container {
                                    visible: contactItem.ListItem.active
                                    background: Color.create(contactItem.ListItem.view.pressed)
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Fill
                                }
                            }
                        }
                    ]
                    onTriggered: {
                        var person = contactsModel.data(indexPath);
                        if (person.roomId !== "") rootPane.goToRoom(person.roomId);
                        else showProfile(person);
                    }
                }
            }
            onCreationCompleted: {
                matrixApi.presenceChanged.connect(function(roomId) { contactsPage.showPresence(roomId); });
                matrixApi.statusChanged.connect(function(userId) {
                    if (userId === matrixApi.userId) contactsPage.ownStatus = matrixApi.statusMessage(userId);
                });
                matrixApi.mediaDownloaded.connect(function(mxc, localPath) { contactsPage.showFace(mxc, localPath); });
                matrixApi.memberNameChanged.connect(function(roomId, userId) { contactsPage.showName(roomId, userId); });
                matrixApi.roomListChanged.connect(function() { contactsPage.fill(); });
                matrixApi.roomsReceived.connect(function(rooms) { contactsPage.fill(); });
                matrixApi.roomLeft.connect(function(roomId) { contactsPage.fill(); });
                matrixApi.ownProfileChanged.connect(function() { contactsPage.fill(); });
                phoneBook.changed.connect(function() { contactsPage.fill(); });
                matrixApi.showDisplayNamesChanged.connect(function() { contactsPage.fill(); });
                matrixApi.usualLooksChanged.connect(function() { contactsPage.fill(); });
            }
        }
    }

    Tab {
        title: qsTr("Settings")
        imageSource: rootPane.art + "tab_settings.png"
        NavigationPane {
            id: settingsPane
            peekEnabled: false
            onPopTransitionEnded: {
                if (page.objectName === "accountsPage") rootPane.accountsPage = null;
                page.destroy();
            }

            Page {
                titleBar: TitleBar {
                    title: qsTr("Settings")
                }
                // A list, as the trackpad only moves between things that it can select
                Container {
                    ListView {
                        property string userId: matrixApi.userId
                        property string backupStatus: matrixApi.backupStatus
                        property string pressed: rootPane.accentTint("33")
                        dataModel: ArrayDataModel { id: settingsModel }
                        onCreationCompleted: {
                            var rows = [
                                { key: "profile", title: qsTr("Your profile"), note: qsTr("Name and picture") },
                                { key: "accounts", title: qsTr("Accounts"), note: "" },
                                { key: "chats", title: qsTr("Chats and privacy"), note: qsTr("What others see, photos, Enter key, reactions") },
                                { key: "theme", title: qsTr("Chat theme"), note: qsTr("Message style, colors and background") },
                                { key: "security", title: qsTr("Security"), note: "" },
                                { key: "storage", title: qsTr("Storage"), note: qsTr("Downloaded photos, videos and files") },
                                { key: "about", title: qsTr("Help and about"), note: qsTr("Hub status and debug log") }
                            ];
                            for (var i = 0; i < rows.length; i++) settingsModel.append(rows[i]);
                        }
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: settingsItem
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(settingsItem.ListItem.view.pressed) : Color.Transparent
                                    Container {
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        leftPadding: 20; rightPadding: 20; topPadding: 16; bottomPadding: 16
                                        Container {
                                            verticalAlignment: VerticalAlignment.Center
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            Label {
                                                text: ListItemData.title
                                                bottomMargin: 0
                                            }
                                            Label {
                                                visible: text !== ""
                                                text: ListItemData.key === "accounts" ? settingsItem.ListItem.view.userId
                                                    : ListItemData.key === "security" ? settingsItem.ListItem.view.backupStatus
                                                    : ListItemData.note
                                                textFormat: TextFormat.Plain
                                                multiline: true
                                                autoSize.maxLineCount: 2
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: Color.create("#888888")
                                                topMargin: 0
                                            }
                                        }
                                        Label {
                                            text: "\u203A"
                                            textStyle.fontSize: FontSize.XLarge
                                            textStyle.color: Color.create("#888888")
                                            verticalAlignment: VerticalAlignment.Center
                                            leftMargin: 20
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        onTriggered: {
                            var key = settingsModel.data(indexPath).key;
                            if (key === "profile") profileSheet.open();
                            else if (key === "accounts") rootPane.openAccounts();
                            else if (key === "chats") rootPane.openSettings(chatSettingsPageDef);
                            else if (key === "theme") backgroundSheet.open();
                            else if (key === "security") rootPane.openSettings(securityPageDef);
                            else if (key === "storage") rootPane.openSettings(storagePageDef);
                            else if (key === "about") rootPane.openSettings(aboutPageDef);
                        }
                    }
                }
            }
        }
    }

    attachedObjects: [
        ComponentDefinition {
            id: accountsPageDef
            Page {
                objectName: "accountsPage"
                // Called when the accounts or the one in use change
                function fill(accounts) { rootPane.fillRows(accountList, accounts); }

                function showUnread() {
                    for (var i = 0; i < accountList.count(); i++) {
                        var row = accountList.at(i);
                        row.unread = accountService.unreadIn(row.number);
                    }
                }

                titleBar: TitleBar { title: qsTr("Accounts") }
                ScrollView {
                    scrollViewProperties.scrollMode: ScrollMode.Vertical
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 20; bottomPadding: 20; leftPadding: 20; rightPadding: 20
                        layout: StackLayout {}

                        Container {
                            id: accountList
                            horizontalAlignment: HorizontalAlignment.Fill
                        }
                        Label {
                            visible: !accountService.allActive
                            text: qsTr("Only the account in use gets new messages and notifications.")
                            multiline: true
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#888888")
                        }
                        Container {
                            visible: rootPane.accountCount > 1
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            topMargin: 20; bottomMargin: 20
                            Label {
                                text: qsTr("Receive messages and calls for all accounts. Uses more battery and data.")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: accountService.allActive
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { accountService.allActive = checked; }
                            }
                        }
                        Button {
                            text: qsTr("Add account")
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 40
                            onClicked: { matrixApi.addAccount(); }
                        }

                        Button {
                            text: qsTr("Log out %1").arg(matrixApi.userId)
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 40
                            onClicked: { logoutDialog.ask(); }
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: chatSettingsPageDef
            Page {
                titleBar: TitleBar { title: qsTr("Chats and Privacy") }
                ScrollView {
                    scrollViewProperties.scrollMode: ScrollMode.Vertical
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 20; bottomPadding: 20; leftPadding: 20; rightPadding: 20
                        layout: StackLayout {}

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Let others see when I've read their messages")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: matrixApi.showReadReceipts
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.showReadReceipts = checked; }
                            }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Let others see when I'm online")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: matrixApi.showPresence
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.showPresence = checked; }
                            }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Let others see when I'm typing")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: matrixApi.showTyping
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.showTyping = checked; }
                            }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Remove location and camera data from photos before sending")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: matrixApi.cleanPhotos
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.cleanPhotos = checked; }
                            }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Voice and video calls. During a call, the phone or computer of the other person can see your internet address.")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: call.allowed
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { call.allowed = checked; }
                            }
                        }

                        Container {
                            visible: call.allowed
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Calls that also work with Element X and Sable. Turn this off to call people with older apps.")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: call.newWay
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { call.newWay = checked; }
                            }
                        }

                        Container {
                            visible: call.allowed
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Turn my camera on when I answer a video call")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: call.cameraOnAnswer
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { call.cameraOnAnswer = checked; }
                            }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Enter key starts a new line instead of sending")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: !matrixApi.enterSends
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.enterSends = !checked; }
                            }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("Show people's display names instead of usernames")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: matrixApi.showDisplayNames
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.showDisplayNames = checked; }
                            }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 40
                            Label {
                                text: qsTr("In Contacts, show people's usual name and picture instead of the ones for our chat")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: matrixApi.usualLooks
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.usualLooks = checked; }
                            }
                        }

                        Button {
                            text: qsTr("Quick reactions")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { quickPage.show(0, false); }
                        }
                        Button {
                            text: qsTr("Blocked people")
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 20
                            onClicked: { blockedPage.show(); }
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: securityPageDef
            Page {
                titleBar: TitleBar { title: qsTr("Security") }
                ScrollView {
                    scrollViewProperties.scrollMode: ScrollMode.Vertical
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 20; bottomPadding: 20; leftPadding: 20; rightPadding: 20
                        layout: StackLayout {}

                        Button {
                            text: qsTr("Restore encrypted messages")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { recoverySheet.open(); }
                        }

                        Label {
                            text: matrixApi.backupStatus
                            multiline: true
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#888888")
                            bottomMargin: 40
                        }

                        Button {
                            text: qsTr("Verify with another device")
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 40
                            onClicked: { rootPane.verifyWithDevice(); }
                        }

                        Button {
                            text: qsTr("Verify with recovery key")
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 40
                            onClicked: { matrixApi.verifyDevice(); }
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 0
                            Label {
                                text: qsTr("Leave out unverified devices of other people")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                checked: matrixApi.leaveOutUnverified
                                verticalAlignment: VerticalAlignment.Center
                                onCheckedChanged: { matrixApi.leaveOutUnverified = checked; }
                            }
                        }
                        Label {
                            text: qsTr("People who verify their devices can only read your new messages on those they verified. People who never set that up can read them on all of theirs.")
                            multiline: true
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#888888")
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: storagePageDef
            Page {
                id: storagePage
                property double media: 0
                property double opened: 0

                function measure() {
                    media = matrixApi.mediaSize();
                    opened = accountService.openedSize();
                }

                function sizeText(bytes) {
                    if (bytes <= 0) return qsTr("nothing");
                    return bytes < 1048576 ? qsTr("%1 KB").arg(Math.ceil(bytes / 1024)) : qsTr("%1 MB").arg((bytes / 1048576).toFixed(1));
                }

                onCreationCompleted: { measure(); }
                attachedObjects: [
                    SystemDialog {
                        id: clearOpenedDialog
                        title: qsTr("Delete Copies")
                        body: qsTr("Delete everything in Downloads, Pingberry? Other files on the phone and the photos you saved stay.")
                        confirmButton.label: qsTr("Delete")
                        cancelButton.label: qsTr("Cancel")
                        onFinished: {
                            if (clearOpenedDialog.result !== SystemUiResult.ConfirmButtonSelection) return;
                            accountService.clearOpened();
                            storagePage.measure();
                        }
                    }
                ]
                titleBar: TitleBar { title: qsTr("Storage") }
                ScrollView {
                    scrollViewProperties.scrollMode: ScrollMode.Vertical
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 20; bottomPadding: 20; leftPadding: 20; rightPadding: 20
                        Label {
                            text: qsTr("Downloaded media: %1").arg(storagePage.sizeText(storagePage.media))
                            textStyle.fontWeight: FontWeight.Bold
                        }
                        Label {
                            text: qsTr("Photos, videos, voice messages and files of this account. They are loaded again when you look at them, as long as the server still has them. What you sent yourself is kept.")
                            multiline: true
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#888888")
                        }
                        Button {
                            text: qsTr("Clear downloaded media")
                            enabled: storagePage.media > 0
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 50
                            onClicked: {
                                matrixApi.stopAudio();
                                matrixApi.clearMedia();
                                storagePage.measure();
                            }
                        }
                        Label {
                            text: qsTr("Copies of opened files: %1").arg(storagePage.sizeText(storagePage.opened))
                            textStyle.fontWeight: FontWeight.Bold
                            topMargin: 50
                        }
                        Label {
                            text: qsTr("Files and videos that you opened, in Downloads, Pingberry, where other apps can read them. This is for all accounts.")
                            multiline: true
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#888888")
                        }
                        Button {
                            text: qsTr("Delete copies")
                            enabled: storagePage.opened > 0
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { clearOpenedDialog.show(); }
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: aboutPageDef
            Page {
                titleBar: TitleBar { title: qsTr("Help and About") }
                ScrollView {
                    scrollViewProperties.scrollMode: ScrollMode.Vertical
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 20; bottomPadding: 20; leftPadding: 20; rightPadding: 20
                        layout: StackLayout {}

                        Button {
                            text: qsTr("Welcome pages")
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 40
                            onClicked: { welcomeSheet.open(); }
                        }

                        Button {
                            text: qsTr("Licenses")
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 40
                            onClicked: { licenseSheet.open(); }
                        }

                        Button {
                            text: qsTr("Hub status")
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 40
                            onClicked: {
                                hubStatusText.text = accountService.hubStatus();
                                hubStatusSheet.open();
                            }
                        }

                        Button {
                            text: qsTr("Debug log")
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: 40
                            onClicked: { debugSheet.open(); }
                        }

                        Label {
                            text: qsTr("Pingberry, a Matrix client for BlackBerry 10\nAn independent app, not made by Matrix or BlackBerry.\n\nCopyright (C) 2026 Bigfoot Creations. Free software under the GNU General Public License, version 3. You may pass it on and change it under the same terms. It comes with no warranty. See Licenses.\n\nWith parts made by others: libolm, h264swdec from Android, Opus, Ogg and opusfile, and Mozilla's root certificates.\nEmoji: Noto Color Emoji, by Google, SIL Open Font License 1.1. Twemoji, by Twitter and other contributors, CC BY 4.0 (creativecommons.org/licenses/by/4.0), font adapted for this app")
                            multiline: true
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#888888")
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: verifyEmojiDef
            Container {
                property alias emoji: cellEmoji.text
                property alias name: cellName.text
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                Label {
                    id: cellEmoji
                    textStyle.base: rootPane.emojiStyle
                    textStyle.fontSize: FontSize.XXLarge
                    horizontalAlignment: HorizontalAlignment.Center
                    bottomMargin: 0
                }
                Label {
                    id: cellName
                    textStyle.fontSize: FontSize.XSmall
                    horizontalAlignment: HorizontalAlignment.Center
                    topMargin: 0
                }
            }
        },
        ComponentDefinition {
            id: switchTabDef
            Tab {
                objectName: "switchTab"
                title: qsTr("Switch account")
                imageSource: rootPane.art + "tab_switch.png"
                Page { Container {} } // only there for a moment
            }
        },
        // Which account to switch to
        Dialog {
            id: pickDialog
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                background: Color.create("#B3000000")
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    minWidth: 620; maxWidth: 620
                    background: rootPane.dark ? Color.create("#282828") : Color.create("#F7F9FA")
                    topPadding: 24; bottomPadding: 24; leftPadding: 24; rightPadding: 24
                    Label {
                        text: qsTr("Switch account")
                        textStyle.fontSize: FontSize.Large
                        textStyle.fontWeight: FontWeight.Bold
                    }
                    ScrollView {
                        maxHeight: 420
                        scrollViewProperties.scrollMode: ScrollMode.Vertical
                        Container {
                            id: pickRows
                            horizontalAlignment: HorizontalAlignment.Fill
                        }
                    }
                    Button {
                        text: qsTr("Cancel")
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: 20
                        onClicked: { pickDialog.close(); }
                    }
                }
            }
        },
        // No notifications from a chat for some time
        Dialog {
            id: muteDialog
            property string roomId: ""
            property string name: ""
            property double until: 0    // it is muted now

            function ask(room, title) {
                roomId = room;
                name = title;
                until = matrixApi.mutedUntil(room);
                open();
            }

            function mute(time) {
                matrixApi.muteUntil(roomId, time);
                close();
            }

            // The next time it is 8 in the morning
            function morning() {
                var d = new Date();
                if (d.getHours() >= 8) d.setDate(d.getDate() + 1);
                d.setHours(8, 0, 0, 0);
                return d.getTime();
            }

            function timeText(time) {
                var d = new Date(time);
                var m = d.getMinutes();
                var text = ((d.getHours() % 12) || 12) + ":" + (m < 10 ? "0" : "") + m + (d.getHours() >= 12 ? qsTr(" PM") : qsTr(" AM"));
                return d.toDateString() === new Date().toDateString() ? text : qsTr("%1 tomorrow").arg(text);
            }

            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                background: Color.create("#B3000000")
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    minWidth: 620; maxWidth: 620
                    background: rootPane.dark ? Color.create("#282828") : Color.create("#F7F9FA")
                    topPadding: 24; bottomPadding: 24; leftPadding: 24; rightPadding: 24
                    Label {
                        text: qsTr("Mute %1").arg(muteDialog.name)
                        textFormat: TextFormat.Plain
                        textStyle.fontWeight: FontWeight.Bold
                    }
                    Label {
                        text: muteDialog.until > 0 ? qsTr("Muted until %1.").arg(muteDialog.timeText(muteDialog.until)) : qsTr("Only on this phone. New messages are still counted.")
                        multiline: true
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: Color.create("#888888")
                    }
                    Button {
                        text: qsTr("For 1 hour")
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: { muteDialog.mute(Date.now() + 3600000); }
                    }
                    Button {
                        text: qsTr("For 8 hours")
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: { muteDialog.mute(Date.now() + 8 * 3600000); }
                    }
                    Button {
                        text: qsTr("Until 8 in the morning")
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: { muteDialog.mute(muteDialog.morning()); }
                    }
                    Button {
                        visible: muteDialog.until > 0
                        text: qsTr("Unmute")
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: { muteDialog.mute(0); }
                    }
                    Button {
                        text: qsTr("Cancel")
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: 20
                        onClicked: { muteDialog.close(); }
                    }
                }
            }
        },
        Dialog {
            id: switchDialog
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                background: Color.create("#B3000000")
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    leftPadding: 40; rightPadding: 40
                    ActivityIndicator {
                        running: true
                        preferredWidth: 160; preferredHeight: 160
                        horizontalAlignment: HorizontalAlignment.Center
                    }
                    Label {
                        id: switchLabel
                        multiline: true
                        textFormat: TextFormat.Plain
                        textStyle.color: Color.White
                        textStyle.textAlign: TextAlign.Center
                        horizontalAlignment: HorizontalAlignment.Center
                    }
                }
            }
        },
        Sheet {
            id: verificationSheet
            content: Page {
                titleBar: TitleBar {
                    title: qsTr("Verify Device")
                    dismissAction: ActionItem {
                        id: verifyClose
                        title: qsTr("Cancel")
                        onTriggered: {
                            var done = verification.state === "done";
                            verification.cancel();
                            verificationSheet.close();
                            // Nothing left to set up after a new login
                            if (done && dmPane.top.objectName === "encryptionSetupPage")
                                rootPane.pushRoomList(dmPane.top.rooms);
                        }
                    }
                }
                ScrollView {
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 40; leftPadding: 30; rightPadding: 30; bottomPadding: 40
                        Label {
                            id: verifyMessage
                            text: ""
                            textFormat: TextFormat.Plain
                            multiline: true
                            bottomMargin: 30
                        }
                        ActivityIndicator {
                            id: verifyBusy
                            visible: false
                            running: visible
                            preferredWidth: 120; preferredHeight: 120
                            horizontalAlignment: HorizontalAlignment.Center
                        }
                        Container {
                            id: verifyRow1
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 20
                        }
                        Container {
                            id: verifyRow2
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            bottomMargin: 20
                        }
                        Label {
                            id: verifyNumbers
                            text: ""
                            visible: text !== ""
                            textStyle.fontSize: FontSize.XLarge
                            horizontalAlignment: HorizontalAlignment.Center
                        }
                        Container {
                            id: verifyChoice
                            visible: false
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            topMargin: 30
                            Button {
                                id: verifyNo
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    if (verification.state === "compare") verification.mismatch();
                                    else verification.decline();
                                }
                            }
                            Button {
                                id: verifyYes
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    if (verification.state === "compare") verification.confirm();
                                    else verification.accept();
                                }
                            }
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: accountRowDef
            Container {
                id: accountRow
                property int number: 0
                property string userId: ""
                property bool current: false
                property int unread: 0
                horizontalAlignment: HorizontalAlignment.Fill
                topMargin: 10; bottomMargin: 10
                Label {
                    visible: accountRow.current
                    text: qsTr("%1 (in use)").arg(accountRow.userId)
                    textFormat: TextFormat.Plain
                    multiline: true
                }
                Button {
                    visible: !accountRow.current
                    text: accountRow.unread > 0 ? qsTr("%1  (%2 new)").arg(accountRow.userId).arg(accountRow.unread) : accountRow.userId
                    horizontalAlignment: HorizontalAlignment.Fill
                    onClicked: { matrixApi.requestAccount(accountRow.number); }
                }
            }
        },
        // A few pages about the app, before the first login. Also in Help and about.
        Sheet {
            id: welcomeSheet
            peekEnabled: false // the pages are swiped sideways
            onOpened: { welcomeNext.requestFocus(); }
            onClosed: {
                accountService.setWelcomeSeen();
                welcomePage.show(0, ScrollAnimation.None);
                if (!matrixApi.hasSavedSession) startSheet.open();
            }
            Page {
                id: welcomePage
                property int current: 0
                property int count: 6

                function dots(number) {
                    var text = "";
                    for (var i = 0; i < number; i++) text += "\u25CF ";
                    return text;
                }

                function show(index, animation) {
                    current = index;
                    welcomeList.scrollToItem([index], animation);
                }

                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    layout: StackLayout {}

                    ListView {
                        id: welcomeList
                        // Each page is as wide as the list, which is known once it is shown
                        property real pageWidth: 0
                        property real pageHeight: 0
                        property bool compact: rootPane.compact
                        property string accent: rootPane.accent
                        horizontalAlignment: HorizontalAlignment.Fill
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: StackListLayout { orientation: LayoutOrientation.LeftToRight }
                        flickMode: FlickMode.SingleItem
                        snapMode: SnapMode.LeadingEdge
                        scrollIndicatorMode: ScrollIndicatorMode.None
                        dataModel: ArrayDataModel { id: welcomeModel }
                        attachedObjects: [
                            LayoutUpdateHandler {
                                onLayoutFrameChanged: {
                                    welcomeList.pageHeight = layoutFrame.height;
                                    if (layoutFrame.width <= 0 || layoutFrame.width === welcomeList.pageWidth) return;
                                    welcomeList.pageWidth = layoutFrame.width;
                                    if (welcomeModel.size() === 0) welcomeList.fill();
                                    else welcomePage.show(welcomePage.current, ScrollAnimation.None); // turned
                                }
                            },
                            ListScrollStateHandler {
                                // Only at rest, as two pages are visible on the way
                                onScrollingChanged: {
                                    if (scrolling) return;
                                    if (atEnd) welcomePage.current = welcomePage.count - 1;
                                    else if (firstVisibleItem.length > 0) welcomePage.current = firstVisibleItem[0];
                                }
                            }
                        ]
                        function fill() {
                            var pages = [
                                { image: "logo", title: qsTr("Welcome to Pingberry"),
                                  text: qsTr("Chat, call and share photos over Matrix, on your BlackBerry. Swipe, or tap Next, for a quick look around.") },
                                { image: "welcome-account", title: qsTr("Your Matrix account"),
                                  text: qsTr("Matrix is an open network with many servers, a bit like email. Use an account that you have, or get a Pingberry PIN: your phone's PIN becomes your address.") },
                                { image: "welcome-lock", title: qsTr("Private chats"),
                                  text: qsTr("Only the people in an encrypted chat can read it, not the servers. On this phone, messages are stored without encryption, so protect it with a password.") },
                                { image: "welcome-looks", title: qsTr("Make it yours"),
                                  text: qsTr("Choose cards or bubbles, colors, a background and emoji in Settings, Chat theme. And if someone needs a nudge, send a PING!!!") },
                                { image: "welcome-video", title: qsTr("Voice and video calls"),
                                  text: qsTr("Call from a chat with one person. When you answer, your camera is off at first. During a call, the other device can see your internet address.") },
                                { image: "welcome-minimise", title: qsTr("Keep it minimised"),
                                  text: qsTr("Messages and calls only arrive while Pingberry is open or minimised, so don't close it. These pages are also in Settings, Help and about.") }
                            ];
                            for (var i = 0; i < pages.length; i++) welcomeModel.append(pages[i]);
                        }
                        // A click of the trackpad, or a tap
                        onTriggered: {
                            var next = indexPath[0] + 1;
                            if (next < welcomePage.count) welcomePage.show(next, ScrollAnimation.Smooth);
                        }
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: welcomeItem
                                    preferredWidth: welcomeItem.ListItem.view.pageWidth
                                    preferredHeight: welcomeItem.ListItem.view.pageHeight
                                    layout: DockLayout {}
                                    Container {
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        verticalAlignment: VerticalAlignment.Center
                                        leftPadding: 50; rightPadding: 50
                                        ImageView {
                                            imageSource: "asset:///images/" + ListItemData.image + ".png"
                                            preferredWidth: welcomeItem.ListItem.view.compact ? 170 : 240
                                            preferredHeight: preferredWidth
                                            horizontalAlignment: HorizontalAlignment.Center
                                            bottomMargin: welcomeItem.ListItem.view.compact ? 20 : 50
                                        }
                                        Label {
                                            text: ListItemData.title
                                            multiline: true; textStyle.textAlign: TextAlign.Center // longer in some languages
                                            textStyle.fontSize: FontSize.XLarge
                                            textStyle.fontWeight: FontWeight.Bold
                                            textStyle.color: Color.create(welcomeItem.ListItem.view.accent)
                                            horizontalAlignment: HorizontalAlignment.Center
                                            bottomMargin: 10
                                        }
                                        Label {
                                            text: ListItemData.text
                                            multiline: true
                                            textStyle.textAlign: TextAlign.Center
                                            horizontalAlignment: HorizontalAlignment.Center
                                        }
                                    }
                                }
                            }
                        ]
                    }
                    // One dot for each page, the one shown in color
                    Container {
                        horizontalAlignment: HorizontalAlignment.Center
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Label {
                            text: welcomePage.dots(welcomePage.current)
                            visible: text !== ""
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#999999")
                            leftMargin: 0; rightMargin: 0
                        }
                        Label {
                            text: welcomePage.dots(1)
                            visible: text !== ""
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create(rootPane.accent)
                            leftMargin: 0; rightMargin: 0
                        }
                        Label {
                            text: welcomePage.dots(welcomePage.count - 1 - welcomePage.current)
                            visible: text !== ""
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#999999")
                            leftMargin: 0; rightMargin: 0
                        }
                    }
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        leftPadding: 20; rightPadding: 20; bottomPadding: 16
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Button {
                            // Stays in its place on the last page, so that the other doesn't jump
                            text: welcomePage.current > 0 ? qsTr("Back") : qsTr("Skip")
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                if (welcomePage.current > 0) welcomePage.show(welcomePage.current - 1, ScrollAnimation.Smooth);
                                else welcomeSheet.close();
                            }
                        }
                        Button {
                            id: welcomeNext
                            text: welcomePage.current < welcomePage.count - 1 ? qsTr("Next")
                                : matrixApi.hasSavedSession ? qsTr("Done") : qsTr("Get started")
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                if (welcomePage.current < welcomePage.count - 1)
                                    welcomePage.show(welcomePage.current + 1, ScrollAnimation.Smooth);
                                else welcomeSheet.close();
                            }
                        }
                    }
                }
            }
        },
        Sheet {
            id: licenseSheet
            // A list of paragraphs, as one label with all of it would be very slow
            onOpened: {
                var parts = accountService.licenseText();
                licenseModel.clear();
                for (var i = 0; i < parts.length; i++) licenseModel.append({ text: parts[i] });
            }
            onClosed: { licenseModel.clear(); }
            Page {
                titleBar: TitleBar {
                    title: qsTr("Licenses")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { licenseSheet.close(); }
                    }
                }
                Container {
                    ListView {
                        dataModel: ArrayDataModel { id: licenseModel }
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    leftPadding: 20; rightPadding: 20; topPadding: 10; bottomPadding: 10
                                    Label {
                                        text: ListItemData.text
                                        multiline: true
                                        textFormat: TextFormat.Plain
                                        textStyle.fontSize: FontSize.XSmall
                                    }
                                }
                            }
                        ]
                    }
                }
            }
        },
        // Which way in: an account that someone has, or a new one on our own server. Also for
        // another account.
        Sheet {
            id: startSheet
            peekEnabled: false
            Page {
                id: startPage
                property bool others: false     // there are accounts to go back to
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    layout: DockLayout {}
                    attachedObjects: [ LayoutUpdateHandler { id: startPlace } ]
                    ScrollView {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        scrollViewProperties.scrollMode: ScrollMode.Vertical
                        Container {
                            // As high as the page, so that what is in it can be in the middle
                            minHeight: startPlace.layoutFrame.height
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Center
                                topPadding: 30; leftPadding: 40; rightPadding: 40; bottomPadding: 30
                                ImageView {
                                    imageSource: "asset:///images/logo.png"
                                    preferredWidth: rootPane.compact ? 120 : 180
                                    preferredHeight: preferredWidth
                                    horizontalAlignment: HorizontalAlignment.Center
                                }
                                Label {
                                    text: startPage.others ? qsTr("Add an account") : qsTr("Let's get you chatting")
                                    multiline: true; textStyle.textAlign: TextAlign.Center // longer in some languages
                                    textStyle.fontSize: FontSize.XLarge
                                    textStyle.fontWeight: FontWeight.Bold
                                    textStyle.color: Color.create(rootPane.accent)
                                    horizontalAlignment: HorizontalAlignment.Center
                                    bottomMargin: rootPane.compact ? 20 : 50
                                }
                                Button {
                                    text: qsTr("Get a Pingberry PIN")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    bottomMargin: 0
                                    onClicked: { pinPage.show(); }
                                }
                                Label {
                                    text: qsTr("New to Matrix? Your phone's PIN becomes your address.")
                                    multiline: true
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.color: Color.create("#888888")
                                    bottomMargin: 30
                                }
                                Button {
                                    text: qsTr("I have a Matrix account")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    bottomMargin: 0
                                    onClicked: { loginSheet.open(); }
                                }
                                Label {
                                    text: qsTr("Log in with your address and password, on any server.")
                                    multiline: true
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.color: Color.create("#888888")
                                    bottomMargin: 30
                                }
                                Button {
                                    visible: startPage.others
                                    text: qsTr("Cancel")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: { matrixApi.cancelAddAccount(); }
                                }
                            }
                        }
                    }
                }
            }
        },
        Sheet {
            id: pinSheet
            Page {
                id: pinPage
                property string pin: ""
                property string signUp: ""      // see signUpChecked(), empty while asking

                function show() {
                    pin = accountService.phonePin();
                    signUp = "";
                    if (pin !== "") matrixApi.checkSignUp();
                    pinSheet.open();
                }

                titleBar: TitleBar {
                    title: qsTr("Your Pingberry PIN")
                    dismissAction: ActionItem {
                        title: qsTr("Back")
                        onTriggered: { pinSheet.close(); }
                    }
                }
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    layout: DockLayout {}
                    attachedObjects: [ LayoutUpdateHandler { id: pinPlace } ]
                    ScrollView {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        scrollViewProperties.scrollMode: ScrollMode.Vertical
                        Container {
                            // As high as the page, so that what is in it can be in the middle
                            minHeight: pinPlace.layoutFrame.height
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Center
                                topPadding: 30; leftPadding: 40; rightPadding: 40; bottomPadding: 30
                                Label {
                                    visible: pinPage.pin !== ""
                                    text: pinPage.pin
                                    textStyle.fontSize: FontSize.XXLarge
                                    textStyle.fontWeight: FontWeight.Bold
                                    textStyle.color: Color.create(rootPane.accent)
                                    horizontalAlignment: HorizontalAlignment.Center
                                    bottomMargin: 0
                                }
                                Label {
                                    visible: pinPage.pin !== ""
                                    text: matrixApi.pinAddress(pinPage.pin)
                                    textFormat: TextFormat.Plain
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.color: Color.create("#888888")
                                    horizontalAlignment: HorizontalAlignment.Center
                                    bottomMargin: 30
                                }
                                Label {
                                    text: pinPage.pin !== ""
                                        ? qsTr("This is the PIN of your phone. Friends on Pingberry only need the PIN to find you, and people on other servers use the whole address.\n\nEveryone you write to can see it. It can't be changed later, and stays yours when you change phones.\n\nYou need an invite code to sign up.")
                                        : qsTr("Pingberry can't read your phone's PIN. Allow it in the phone's Settings, under Security and Privacy, Application Permissions, Pingberry. Then come back here.")
                                    multiline: true
                                    bottomMargin: 30
                                }
                                ActivityIndicator {
                                    running: pinPage.pin !== "" && pinPage.signUp === ""; visible: running
                                    horizontalAlignment: HorizontalAlignment.Center
                                }
                                Label {
                                    visible: pinPage.pin !== "" && pinPage.signUp !== "" && pinPage.signUp !== "open"
                                    text: pinPage.signUp === "closed" ? qsTr("Pingberry PINs aren't available yet. Until then, you can use an account on another Matrix server.")
                                        : qsTr("Could not reach pingberry.online. Check your connection and try again.")
                                    multiline: true
                                    textStyle.fontWeight: FontWeight.Bold
                                    bottomMargin: 20
                                }
                                Button {
                                    visible: pinPage.pin !== "" && pinPage.signUp === "open"
                                    text: qsTr("Use this PIN")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: { signUpPage.show(); }
                                }
                                Button {
                                    visible: pinPage.pin === "" || pinPage.signUp === "unreachable"
                                    text: qsTr("Try again")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: { pinPage.show(); }
                                }
                                Button {
                                    text: qsTr("I have a Matrix account")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: {
                                        pinSheet.close();
                                        loginSheet.open();
                                    }
                                }
                            }
                        }
                    }
                }
            }
        },
        Sheet {
            id: signUpSheet
            peekEnabled: false
            Page {
                id: signUpPage
                property string problem: ""
                property string invite: ""
                property string first: ""
                property string second: ""
                property bool wrong: second !== "" && second !== first.substring(0, second.length)

                function show() {
                    problem = "";
                    signUpInvite.text = ""; invite = "";
                    signUpFirst.text = ""; first = "";
                    signUpSecond.text = ""; second = "";
                    signUpRules.checked = false;
                    signUpSheet.open();
                }

                function go() {
                    if (matrixApi.loading) return;
                    problem = invite.replace(/[\s\-]/g, "") === "" ? qsTr("Enter your invite code first.")
                            : first.length < 10 ? qsTr("The password needs at least 10 characters.")
                            : first !== second ? qsTr("The two passwords are not the same.")
                            : !signUpRules.checked ? qsTr("Please accept the rules first.") : "";
                    if (problem === "") matrixApi.signUp(pinPage.pin, first, invite);
                }

                titleBar: TitleBar {
                    title: qsTr("Sign Up")
                    dismissAction: ActionItem {
                        title: qsTr("Back")
                        enabled: !matrixApi.loading
                        onTriggered: { signUpSheet.close(); }
                    }
                }
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    layout: DockLayout {}
                    attachedObjects: [ LayoutUpdateHandler { id: signUpPlace } ]
                    ScrollView {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        scrollViewProperties.scrollMode: ScrollMode.Vertical
                        Container {
                            minHeight: signUpPlace.layoutFrame.height
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Center
                                topPadding: 30; leftPadding: 40; rightPadding: 40; bottomPadding: 30
                                Label { text: qsTr("Invite code"); textStyle.fontSize: FontSize.Small; bottomMargin: 4 }
                                TextField {
                                    id: signUpInvite
                                    hintText: qsTr("From whoever invited you")
                                    enabled: !matrixApi.loading
                                    onTextChanging: { signUpPage.invite = text; }
                                    onTextChanged: { signUpPage.invite = text; }
                                    input.flags: TextInputFlag.AutoCapitalizationOff | TextInputFlag.AutoCorrectionOff | TextInputFlag.PredictionOff | TextInputFlag.SpellCheckOff | TextInputFlag.AutoPeriodOff | TextInputFlag.WordSubstitutionOff
                                    bottomMargin: 20
                                }
                                Label { text: qsTr("Password for PIN %1").arg(pinPage.pin); textStyle.fontSize: FontSize.Small; bottomMargin: 4 }
                                TextField {
                                    id: signUpFirst
                                    hintText: qsTr("At least 10 characters")
                                    inputMode: TextFieldInputMode.Password
                                    enabled: !matrixApi.loading
                                    onTextChanging: { signUpPage.first = text; }
                                    onTextChanged: { signUpPage.first = text; }
                                    bottomMargin: 20
                                }
                                Label { text: qsTr("The same again"); textStyle.fontSize: FontSize.Small; bottomMargin: 4 }
                                TextField {
                                    id: signUpSecond
                                    hintText: qsTr("Password")
                                    inputMode: TextFieldInputMode.Password
                                    enabled: !matrixApi.loading
                                    onTextChanging: { signUpPage.second = text; }
                                    onTextChanged: { signUpPage.second = text; }
                                    bottomMargin: 20
                                }
                                Container {
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                    Label {
                                        text: qsTr("No spam, no harassment, nothing illegal. Accounts that break these rules are closed. If I forget my password, only whoever runs the server can help. I accept this.")
                                        multiline: true
                                        textStyle.fontSize: FontSize.Small
                                        verticalAlignment: VerticalAlignment.Center
                                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                    }
                                    ToggleButton {
                                        id: signUpRules
                                        enabled: !matrixApi.loading
                                        verticalAlignment: VerticalAlignment.Center
                                    }
                                }
                                Label {
                                    visible: text !== ""
                                    text: signUpPage.wrong ? qsTr("The two passwords are not the same.")
                                        : signUpPage.problem !== "" ? signUpPage.problem : matrixApi.errorMessage
                                    multiline: true
                                    textStyle.color: Color.Red
                                    textStyle.fontSize: FontSize.Small
                                }
                                Button {
                                    text: matrixApi.loading ? qsTr("One moment...") : qsTr("Get my PIN")
                                    enabled: !matrixApi.loading
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    topMargin: 20
                                    onClicked: { signUpPage.go(); }
                                }
                            }
                        }
                    }
                }
            }
        },
        // The recovery key of a new account. There is no way past it without the file.
        Sheet {
            id: newKeySheet
            peekEnabled: false
            onClosed: { newKeyPage.state = "making"; newKeyPage.fileName = ""; newKeyPage.key = ""; } // for the next account
            Page {
                id: newKeyPage
                property string state: "making"     // or "ready" or "failed"
                property string problem: ""
                property string key: ""
                property string fileName: ""        // once it is saved

                function show() {
                    if (state === "ready" && fileName !== "") return; // open, and saved already
                    newKeySheet.open();
                    make();
                }

                function make() {
                    state = "making";
                    problem = "";
                    fileName = "";
                    matrixApi.createRecovery();
                }

                titleBar: TitleBar { title: qsTr("Your Recovery Key") }
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    layout: DockLayout {}
                    attachedObjects: [ LayoutUpdateHandler { id: newKeyPlace } ]
                    ScrollView {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        scrollViewProperties.scrollMode: ScrollMode.Vertical
                        Container {
                            minHeight: newKeyPlace.layoutFrame.height
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Center
                                topPadding: 30; leftPadding: 40; rightPadding: 40; bottomPadding: 30
                                ActivityIndicator {
                                    running: newKeyPage.state === "making"; visible: running
                                    preferredWidth: 100
                                    horizontalAlignment: HorizontalAlignment.Center
                                }
                                Label {
                                    text: newKeyPage.state === "making" ? qsTr("Your account is ready. Making your keys...")
                                        : newKeyPage.state === "failed" ? newKeyPage.problem
                                        : newKeyPage.fileName !== "" ? qsTr("Saved in Documents as %1.\n\nCopy it off your phone soon: if you lose the phone, you lose the file with it. Other apps on the phone can read it too.").arg(newKeyPage.fileName)
                                        : qsTr("With this key you can read your encrypted messages on a new phone. Nobody can give you another one, also not Pingberry.")
                                    multiline: true
                                    textFormat: TextFormat.Plain
                                    bottomMargin: 20
                                }
                                Label {
                                    visible: newKeyPage.state === "ready"
                                    text: newKeyPage.key
                                    multiline: true
                                    textFormat: TextFormat.Plain
                                    textStyle.fontWeight: FontWeight.Bold
                                    textStyle.textAlign: TextAlign.Center
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    bottomMargin: 20
                                }
                                Label {
                                    visible: newKeyPage.state === "ready" && newKeyPage.problem !== ""
                                    text: newKeyPage.problem
                                    multiline: true
                                    textStyle.color: Color.Red
                                    textStyle.fontSize: FontSize.Small
                                }
                                Button {
                                    visible: newKeyPage.state === "failed"
                                    text: qsTr("Try again")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: { newKeyPage.make(); }
                                }
                                Button {
                                    visible: newKeyPage.state === "ready"
                                    text: newKeyPage.fileName === "" ? qsTr("Save as a file") : qsTr("Save again")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: {
                                        newKeyPage.fileName = accountService.saveRecoveryFile(matrixApi.userId, matrixApi.recoveryFileText());
                                        newKeyPage.problem = newKeyPage.fileName !== "" ? "" : qsTr("The file could not be saved. Is there enough space on the phone?");
                                    }
                                }
                                Button {
                                    visible: newKeyPage.state === "ready"
                                    enabled: newKeyPage.fileName !== ""
                                    text: qsTr("Continue")
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: {
                                        matrixApi.recoverySaved();
                                        newKeySheet.close();
                                    }
                                }
                            }
                        }
                    }
                }
            }
        },
        Sheet {
            id: loginSheet
            content: Page {
                titleBar: TitleBar {
                    title: qsTr("Log In")
                    dismissAction: ActionItem {
                        title: qsTr("Back")
                        enabled: !matrixApi.loading
                        onTriggered: { loginSheet.close(); }
                    }
                }
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    layout: DockLayout {}
                    attachedObjects: [ LayoutUpdateHandler { id: loginPlace } ]
                    ScrollView {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        scrollViewProperties.scrollMode: ScrollMode.Vertical
                        Container {
                            // As high as the page, so that what is in it can be in the middle
                            minHeight: loginPlace.layoutFrame.height
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Center
                                topPadding: 40; leftPadding: 30; rightPadding: 30; bottomPadding: 40
                                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                                ImageView {
                                    imageSource: "asset:///images/logo.png"
                                    horizontalAlignment: HorizontalAlignment.Center
                                }
                                Label {
                                    text: "Pingberry"
                                    textStyle.fontSize: FontSize.XXLarge; textStyle.fontWeight: FontWeight.Bold; textStyle.color: Color.create(rootPane.accent)
                                    horizontalAlignment: HorizontalAlignment.Center; bottomMargin: 40
                                }
                                
                                Label { text: qsTr("Homeserver"); textStyle.fontSize: FontSize.Small; bottomMargin: 4 }
                                TextField {
                                    id: homeserverField
                                    hintText: "https://matrix.org"; text: "https://matrix.org"
                                    inputMode: TextFieldInputMode.Url; bottomMargin: 20
                                }
                                Label { text: qsTr("Username"); textStyle.fontSize: FontSize.Small; bottomMargin: 4 }
                                TextField {
                                    id: usernameField
                                    hintText: "@user:matrix.org"; inputMode: TextFieldInputMode.EmailAddress; bottomMargin: 20
                                }
                                Label { text: qsTr("Password"); textStyle.fontSize: FontSize.Small; bottomMargin: 4 }
                                TextField {
                                    id: passwordField
                                    hintText: qsTr("Password"); inputMode: TextFieldInputMode.Password; bottomMargin: 30
                                }
                                
                                Label {
                                    text: matrixApi.errorMessage; textStyle.color: Color.Red
                                    textStyle.fontSize: FontSize.Small; multiline: true; visible: matrixApi.errorMessage.length > 0; bottomMargin: 16
                                }
                                
                                Button {
                                    text: matrixApi.loading ? qsTr("Logging in...") : qsTr("Login")
                                    enabled: !matrixApi.loading; horizontalAlignment: HorizontalAlignment.Fill
                                    onClicked: {
                                        rootPane.isNewLogin = true;
                                        matrixApi.login(homeserverField.text, usernameField.text, passwordField.text);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: encryptionSetupPageDef
            Page {
                id: setupPage
                objectName: "encryptionSetupPage"
                property variant rooms: []
                titleBar: TitleBar { title: qsTr("Encryption Setup") }
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    layout: DockLayout {}
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Center
                        topPadding: 40; leftPadding: 30; rightPadding: 30
                        Label {
                            text: qsTr("To read your encrypted messages, set up your encryption keys. You can do this later in Settings, Security.")
                            multiline: true; bottomMargin: 40
                        }
                        Button {
                            text: qsTr("Compare emoji with another device")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { rootPane.verifyWithDevice(); }
                        }
                        Button {
                            text: qsTr("I have a recovery key")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { recoverySheet.open(); }
                        }
                        Button {
                            text: qsTr("I have a key backup file")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: {
                                var backupPage = keyBackupPageDef.createObject();
                                backupPage.rooms = rooms;
                                dmPane.push(backupPage);
                            }
                        }
                        Button {
                            text: qsTr("Skip for now")
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 20
                            onClicked: {
                                rootPane.pushRoomList(rooms);
                            }
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: keyBackupPageDef
            Page {
                id: backupPage
                objectName: "keyBackupPage"
                property variant rooms: []
                property string selectedPath: ""
                titleBar: TitleBar { title: qsTr("Import Key Backup") }
                Container {
                    topPadding: 40; leftPadding: 30; rightPadding: 30
                    Label {
                        text: qsTr("Select your exported Matrix key backup (.txt) and enter its passphrase.")
                        multiline: true; bottomMargin: 30
                    }
                    Button {
                        text: selectedPath === "" ? qsTr("Select backup file") : qsTr("File: %1").arg(selectedPath)
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: {
                            rootPane.activeFileRequester = backupPage;
                            keyPicker.open();
                        }
                    }
                    TextField {
                        id: passphraseField
                        hintText: qsTr("Passphrase for .txt backup")
                        inputMode: TextFieldInputMode.Password
                        text: matrixApi.backupPassphrase
                        bottomMargin: 20
                        onTextChanged: { matrixApi.backupPassphrase = text }
                    }
                    Button {
                        text: qsTr("Import")
                        horizontalAlignment: HorizontalAlignment.Fill
                        enabled: (selectedPath !== "" && !matrixApi.loading)
                        onClicked: {
                            matrixApi.importBackupFile(selectedPath, passphraseField.text);
                        }
                    }
                    
                    Label {
                        text: matrixApi.errorMessage !== "" ? matrixApi.errorMessage : matrixApi.successMessage
                        visible: text !== ""
                        textStyle.color: matrixApi.errorMessage !== "" ? Color.Red : Color.create(rootPane.accent)
                        textStyle.fontSize: FontSize.Small; multiline: true; topMargin: 20
                    }
                    
                    ActivityIndicator {
                        running: matrixApi.loading; visible: running
                        horizontalAlignment: HorizontalAlignment.Center; topMargin: 20
                    }
                }
                onCreationCompleted: {
                    matrixApi.backupImported.connect(function(success, message) {
                        if (success) {
                            rootPane.pushRoomList(rooms);
                        } else {
                            backupResultDialog.body = message;
                            backupResultDialog.show();
                        }
                    });
                }
            }
        },
        Sheet {
            id: hubStatusSheet
            Page {
                titleBar: TitleBar {
                    title: qsTr("Hub Status")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { hubStatusSheet.close(); }
                    }
                    acceptAction: ActionItem {
                        title: qsTr("Refresh")
                        onTriggered: { hubStatusText.text = accountService.hubStatus(); }
                    }
                }
                Container {
                    TextArea {
                        id: hubStatusText
                        editable: false
                        textStyle.fontSize: FontSize.XSmall
                    }
                }
            }
        },
        // A voice call, see src/Call. It opens by itself when someone calls.
        Sheet {
            id: callSheet
            peekEnabled: false
            onOpened: { call.attachVideoView(callVideoWindow); call.attachPreview(callPreviewWindow); }
            content: Page {
                id: callPage
                property string name: call.name // from the account of the call, which may not be the one in use
                property string facePath: call.face
                property int number: 0      // of the call, for closing the page after it
                property bool recordingVoice: false // leaving a message after no answer
                property string recordingRoom: ""   // where the voice message goes; the call may change
                // With video in it the page looks like the phone's own video calls: their picture fills
                // it, and ours and the buttons are small, on top
                // In every shared call there can be video, so there it depends on whether there is
                property bool videoLook: call.phase === "talking" && (call.video ||
                                         (call.camera !== "" && (!call.shared || call.videoOffered || call.camera !== "off")))
                // The picture steps back when the phase needs a tall stack below it
                property int avatarSize: call.phase === "incoming" ? (rootPane.compact ? (call.plain ? 120 : 170) : 220) :
                                        call.phase === "unanswered" ? (rootPane.compact ? 180 : 240) :
                                        (rootPane.compact ? 220 : 340)

                function changed() {
                    if (call.phase === "") return;
                    if (call.phase === "ended") {
                        // Longer if there is something to read
                        accountService.wait(call.state.length > 30 ? 10000 : 2500, "call " + number);
                        return;
                    }
                    if (call.phase !== "incoming" && call.phase !== "outgoing") return;
                    if (recordingVoice) cancelVoiceMessage(); // a new call replaces the old one
                    number++;
                    matrixApi.stopAudio();
                    callSheet.open();
                }

                function timeText(seconds) {
                    var s = seconds % 60;
                    return Math.floor(seconds / 60) + ":" + (s < 10 ? "0" : "") + s;
                }

                // After no answer: record a voice message for this room
                function startVoiceMessage() {
                    matrixApi.stopAudio();
                    recordingRoom = call.roomId;
                    recordingVoice = true;
                    voiceRecorder.start();
                }

                function stopVoiceMessage() {
                    voiceRecorder.stop(); // recordingFinished() sends it
                }

                function cancelVoiceMessage() {
                    recordingVoice = false;
                    voiceRecorder.cancel();
                }

                // Open the chat, so that a written message can be sent
                function writeMessage() {
                    var room = call.roomId;
                    call.dismiss();
                    callSheet.close();
                    rootPane.goToRoom(room);
                }

                Container {
                    layout: DockLayout {}
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    background: Color.create("#131318")
                    // The other side's video, see VideoWindow. Hidden in a voice call, as it
                    // would be a black area.
                    ForeignWindowControl {
                        id: callVideoWindow
                        windowId: "pingberry-call-video"
                        updatedProperties: WindowProperty.Size | WindowProperty.Position
                        visible: call.video
                        preferredWidth: 720
                        preferredHeight: rootPane.compact ? 720 : 540
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        onCreationCompleted: { call.attachVideoView(callVideoWindow) }
                    }
                    // The picture, large and high, as on the phone's own call screen
                    ImageView {
                        imageSource: callPage.facePath !== "" ? callPage.facePath : "asset:///images/default_avatar.png"
                        preferredWidth: avatarSize
                        preferredHeight: avatarSize
                        scalingMethod: ScalingMethod.AspectFill
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Top
                        topMargin: rootPane.compact ? 24 : 48
                        visible: !call.video // the video takes its place when there is one
                    }
                    // Who it is and how long, over the video
                    Container {
                        visible: callPage.videoLook
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Top
                        background: Color.create(0, 0, 0, 0.45)
                        leftPadding: 20; rightPadding: 20; topPadding: 8; bottomPadding: 8
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Label {
                                text: callPage.name
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.color: Color.White
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            Label {
                                text: call.held ? qsTr("On hold") :
                                      call.camera === "starting" ? qsTr("Starting the camera...") :
                                      call.camera === "failed" ? qsTr("The camera stopped") :
                                      call.muted ? qsTr("Muted  %1").arg(callPage.timeText(call.seconds)) : callPage.timeText(call.seconds)
                                textFormat: TextFormat.Plain
                                textStyle.color: Color.White
                                verticalAlignment: VerticalAlignment.Center
                            }
                        }
                        Label {
                            visible: call.plain
                            text: qsTr("Not encrypted: the server could listen in")
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#FFCC4D")
                            topMargin: 0
                        }
                    }
                    // Our own picture, and the buttons beside it
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Bottom
                        visible: callPage.videoLook
                        enabled: !call.atEar
                        leftPadding: 16; rightPadding: 16; bottomPadding: 16
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        // The camera draws into it. There from the moment the camera starts, so
                        // that its window gets the right place at once.
                        ForeignWindowControl {
                            id: callPreviewWindow
                            windowId: "pingberry-call-preview"
                            updatedProperties: WindowProperty.Size | WindowProperty.Position | WindowProperty.Visible
                            visible: call.camera === "on" || call.camera === "starting"
                            preferredWidth: 216
                            preferredHeight: 162
                            verticalAlignment: VerticalAlignment.Bottom
                            rightMargin: 8
                            onCreationCompleted: { call.attachPreview(callPreviewWindow) }
                        }
                        ImageView {
                            imageSource: call.muted ? "asset:///images/call-mic-off.png" : "asset:///images/call-mic.png"
                            preferredWidth: 92; preferredHeight: 92
                            scalingMethod: ScalingMethod.AspectFit
                            verticalAlignment: VerticalAlignment.Bottom
                            rightMargin: 8
                            onTouch: { if (event.isUp()) call.muted = !call.muted; }
                        }
                        ImageView {
                            imageSource: call.loud ? "asset:///images/call-speaker-on.png" : "asset:///images/call-speaker.png"
                            preferredWidth: 92; preferredHeight: 92
                            scalingMethod: ScalingMethod.AspectFit
                            verticalAlignment: VerticalAlignment.Bottom
                            rightMargin: 8
                            onTouch: { if (event.isUp()) call.loud = !call.loud; }
                        }
                        // Our camera, only if the other side takes video. Off until it is tapped.
                        ImageView {
                            visible: call.camera !== ""
                            opacity: call.camera === "starting" || call.camera === "stopping" ? 0.5 : 1.0
                            imageSource: call.camera === "on" ? "asset:///images/call-camera.png" : "asset:///images/call-camera-off.png"
                            preferredWidth: 92; preferredHeight: 92
                            scalingMethod: ScalingMethod.AspectFit
                            verticalAlignment: VerticalAlignment.Bottom
                            onTouch: { if (event.isUp()) call.setCamera(call.camera === "off" || call.camera === "failed"); }
                        }
                        Container {
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        }
                        ImageView {
                            imageSource: "asset:///images/call-hangup.png"
                            preferredWidth: 140; preferredHeight: 92
                            scalingMethod: ScalingMethod.AspectFit
                            verticalAlignment: VerticalAlignment.Bottom
                            onTouch: { if (event.isUp()) call.hangUp(); }
                        }
                    }
                    Container {
                        visible: !callPage.videoLook
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Bottom
                        leftPadding: 20; rightPadding: 20; bottomPadding: 20
                        // The name and the state at the lower left, as on the phone's own screen
                        Label {
                            text: callPage.name
                            textFormat: TextFormat.Plain
                            textStyle.base: rootPane.emojiStyle
                            textStyle.fontSize: FontSize.XXLarge
                            textStyle.color: Color.White
                            horizontalAlignment: HorizontalAlignment.Left
                            leftMargin: 20
                        }
                        Label {
                            text: call.phase === "talking" ? (call.held ? qsTr("%1  On hold during a phone call").arg(callPage.timeText(call.seconds)) : call.muted ? qsTr("%1  Muted").arg(callPage.timeText(call.seconds)) : callPage.timeText(call.seconds)) : (call.phase === "incoming" ? (call.forAccount !== "" ? (call.videoOffered ? qsTr("Incoming video call to %1").arg(call.forAccount) : qsTr("Incoming call to %1").arg(call.forAccount)) : (call.videoOffered ? qsTr("Incoming video call") : qsTr("Incoming call"))) : call.state)
                            textFormat: TextFormat.Plain
                            multiline: true
                            textStyle.color: Color.create("#C8CED6")
                            horizontalAlignment: HorizontalAlignment.Left
                            leftMargin: 20
                            bottomMargin: 16
                        }
                        Label {
                            visible: call.shared && call.people !== "" && call.people !== call.name
                            text: qsTr("With %1").arg(call.people)
                            textFormat: TextFormat.Plain
                            multiline: true
                            textStyle.base: rootPane.emojiStyle
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#C8CED6")
                            horizontalAlignment: HorizontalAlignment.Left
                            leftMargin: 20
                        }
                        Label {
                            visible: call.plain && call.active
                            text: qsTr("Not encrypted: the server could listen in")
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#FFCC4D")
                            horizontalAlignment: HorizontalAlignment.Left
                            leftMargin: 20
                        }
                        // So that nobody wonders whether they are seen as soon as they answer
                        Label {
                            visible: (call.phase === "incoming" || call.phase === "outgoing") && call.videoOffered
                            text: call.phase === "outgoing" ? qsTr("Your camera turns on when they answer") :
                                  call.cameraOnAnswer ? qsTr("Your camera turns on when you answer") : qsTr("Your camera stays off until you turn it on")
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: call.cameraOnAnswer || call.phase === "outgoing" ? Color.create("#FFCC4D") : Color.create("#C8CED6")
                            horizontalAlignment: HorizontalAlignment.Left
                            leftMargin: 20
                        }
                        // Silence the ringer without declining, as the round button
                        // on the phone's own incoming call screen; tap again to
                        // resume. A row of its own, so no floating position is needed
                        Container {
                            visible: call.phase === "incoming"
                            horizontalAlignment: HorizontalAlignment.Fill
                            preferredHeight: 110
                            bottomMargin: 10
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Container {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ImageView {
                                imageSource: call.ringerMuted ? "asset:///images/call-bell-off.png" : "asset:///images/call-bell.png"
                                preferredWidth: 110; preferredHeight: 110
                                scalingMethod: ScalingMethod.AspectFit
                                verticalAlignment: VerticalAlignment.Center
                                onTouch: { if (event.isUp()) call.ringerMuted = !call.ringerMuted; }
                            }
                        }
                        // Slide the knob to the green side to answer, to the red
                        // side to decline, as on the phone's own call screen
                        Container {
                            id: answerSlider
                            visible: call.phase === "incoming"
                            horizontalAlignment: HorizontalAlignment.Fill
                            preferredHeight: 190
                            layout: DockLayout {}
                            background: Color.create("#131318") // touches need a background; the page's own color
                            property real knobX: 0
                            property real travel: 245
                            property bool dragging: false
                            property real startX: 0
                            property real startKnobX: 0

                            attachedObjects: [
                                LayoutUpdateHandler {
                                    onLayoutFrameChanged: {
                                        if (layoutFrame.width > 0)
                                            answerSlider.travel = Math.max(100, layoutFrame.width / 2 - 95);
                                    }
                                }
                            ]

                            onTouch: {
                                if (event.isDown()) {
                                    dragging = true;
                                    startX = event.windowX;
                                    startKnobX = knobX;
                                } else if (event.isMove()) {
                                    if (dragging) knobX = Math.max(-travel, Math.min(travel, startKnobX + event.windowX - startX));
                                } else if (dragging) { // up or cancel
                                    dragging = false;
                                    if (knobX <= -travel * 0.6) { knobX = 0; call.accept(); }
                                    else if (knobX >= travel * 0.6) { knobX = 0; call.decline(); }
                                    else knobX = 0;
                                }
                            }

                            // The bar: each end is ONE image with the rounded cap,
                            // the arc and the receiver baked in (made by
                            // branding/make-call-ui.js), and a stretched middle.
                            // Nothing floats but the knob, so the layout cannot
                            // misplace the pieces.
                            Container {
                                verticalAlignment: VerticalAlignment.Center
                                horizontalAlignment: HorizontalAlignment.Fill
                                preferredHeight: 190
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView {
                                    imageSource: "asset:///images/call-end-left.png"
                                    preferredWidth: 190; preferredHeight: 190
                                    scalingMethod: ScalingMethod.AspectFit
                                    verticalAlignment: VerticalAlignment.Center
                                }
                                ImageView {
                                    imageSource: "asset:///images/call-cap-mid.png"
                                    preferredHeight: 150
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Center
                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                    scalingMethod: ScalingMethod.Fill // a solid color; stretching it is invisible
                                }
                                ImageView {
                                    imageSource: "asset:///images/call-end-right.png"
                                    preferredWidth: 190; preferredHeight: 190
                                    scalingMethod: ScalingMethod.AspectFit
                                    verticalAlignment: VerticalAlignment.Center
                                }
                            }
                            ImageView {
                                imageSource: "asset:///images/call-knob.png"
                                preferredWidth: 132; preferredHeight: 132
                                scalingMethod: ScalingMethod.AspectFit
                                horizontalAlignment: HorizontalAlignment.Center
                                verticalAlignment: VerticalAlignment.Center
                                translationX: answerSlider.knobX
                            }
                        }
                        Button {
                            visible: call.phase === "talking" && call.camera !== "" // the video look has its own
                            enabled: !call.atEar
                            text: qsTr("Turn on the camera")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { call.setCamera(true); }
                        }
                        Container {
                            visible: call.active && call.phase !== "incoming"
                            enabled: !call.atEar // or a key could press them
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Button {
                                text: call.muted ? qsTr("Unmute") : qsTr("Mute")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: { call.muted = !call.muted; }
                            }
                            Button {
                                text: call.loud ? qsTr("Earpiece") : qsTr("Speaker")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: { call.loud = !call.loud; }
                            }
                            Button {
                                text: qsTr("Hang up")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: { call.hangUp(); }
                            }
                        }
                        // It ended with something to read, and stays for a while
                        Button {
                            visible: call.phase === "ended" && call.state.length > 30
                            text: qsTr("Close")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { callSheet.close(); }
                        }
                        // Nobody picked up: leave a message instead
                        Container {
                            visible: call.phase === "unanswered" && !callPage.recordingVoice
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                            Button {
                                text: qsTr("Leave a voice message")
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: { callPage.startVoiceMessage(); }
                            }
                            Button {
                                text: qsTr("Write a message")
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: { callPage.writeMessage(); }
                            }
                            Button {
                                text: qsTr("Close")
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: { call.dismiss(); }
                            }
                        }
                        // Recording a voice message after no answer
                        Container {
                            visible: call.phase === "unanswered" && callPage.recordingVoice
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                            Label {
                                text: qsTr("Recording  %1").arg(Math.floor(voiceRecorder.durationMs / 60000) + ":" + (Math.floor(voiceRecorder.durationMs / 1000) % 60 < 10 ? "0" : "") + Math.floor(voiceRecorder.durationMs / 1000) % 60)
                                textStyle.color: Color.White
                                horizontalAlignment: HorizontalAlignment.Center
                                bottomMargin: 16
                            }
                            Button {
                                text: qsTr("Stop and send")
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: { callPage.stopVoiceMessage(); }
                            }
                            Button {
                                text: qsTr("Cancel")
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: { callPage.cancelVoiceMessage(); }
                            }
                        }
                    }
                    // At the ear: dark, and it takes the touches. Apps can't turn the screen off.
                    Container {
                        visible: call.atEar
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        background: Color.Black
                        onTouch: {}
                    }
                }
                onCreationCompleted: {
                    call.phaseChanged.connect(function() { callPage.changed(); });
                    accountService.waited.connect(function(what) {
                        if (what === "call " + callPage.number && !call.active) callSheet.close();
                    });
                    voiceRecorder.recordingFinished.connect(function(filePath) {
                        if (!callPage.recordingVoice) return;
                        callPage.recordingVoice = false;
                        matrixApi.sendVoiceMessage(callPage.recordingRoom, filePath, voiceRecorder.durationMs,
                                                   "txn" + new Date().getTime(), voiceRecorder.waveform);
                        call.dismiss();
                    });
                    voiceRecorder.recordingFailed.connect(function(message) {
                        if (!callPage.recordingVoice) return;
                        callPage.recordingVoice = false;
                        sendFailedToast.body = message;
                        sendFailedToast.show();
                    });
                }
            }
        },
        Sheet {
            id: debugSheet
            // Only filled while it is open: it can be long, and is slow to show again for
            // every new line
            onOpened: { debugText.text = matrixApi.debugLog; }
            onClosed: { debugText.text = ""; }
            Page {
                titleBar: TitleBar {
                    title: qsTr("Debug Log")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: debugSheet.close()
                    }
                    acceptAction: ActionItem {
                        title: qsTr("Refresh")
                        onTriggered: { debugText.text = matrixApi.debugLog; }
                    }
                }
                Container {
                    TextArea {
                        id: debugText
                        editable: false
                        textStyle.fontSize: FontSize.XXSmall
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                    }
                    Button {
                        text: qsTr("Save as a file")
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: { accountService.saveLog(); }
                    }
                }
            }
        },
        FilePicker {
            id: backgroundPicker
            type: FileType.Picture
            title: qsTr("Choose a Photo")
            onFileSelected: { chatBackground.setPhoto(selectedFiles[0]); }
        },
        ComponentDefinition {
            id: swatchDef
            Container {
                property string name: "default"
                property string accent: ""  // set for a theme, empty for a background
                property bool chosen: accent !== "" ? chatBackground.theme === name
                                    : (chatBackground.choice === "" ? "default" : chatBackground.choice) === name
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                leftMargin: 8; rightMargin: 8; topMargin: 8; bottomMargin: 8
                preferredHeight: 110
                // The frame shows through the padding
                background: Color.create(!chosen ? "#808A949E" : rootPane.dark ? "#F1F3F5" : "#17191C")
                leftPadding: chosen ? 8 : 2
                rightPadding: chosen ? 8 : 2
                topPadding: chosen ? 8 : 2
                bottomPadding: chosen ? 8 : 2
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    preferredHeight: 110
                    background: Color.create(accent !== "" ? accent : rootPane.wallColor(name, rootPane.dark))
                }
                onTouch: {
                    if (event.isUp()) {
                        if (accent !== "") chatBackground.setTheme(name);
                        else if (name === "default") chatBackground.reset();
                        else chatBackground.setColor(name);
                    }
                }
            }
        },
        ComponentDefinition {
            id: inviteDef
            Container {
                id: inviteRow
                property string roomId: ""
                property bool answered: false
                property alias name: inviteName.text
                property alias detail: inviteDetail.text
                horizontalAlignment: HorizontalAlignment.Fill
                background: Color.create(rootPane.accentTint("1F"))
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    topPadding: 16; bottomPadding: 16; leftPadding: 20; rightPadding: 20
                    Label {
                        id: inviteName
                        textFormat: TextFormat.Plain
                        textStyle.fontWeight: FontWeight.Bold
                        bottomMargin: 0
                    }
                    Label {
                        id: inviteDetail
                        textFormat: TextFormat.Plain
                        textStyle.fontSize: FontSize.XSmall
                        multiline: true
                        topMargin: 0
                    }
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        topMargin: 10
                        Button {
                            text: qsTr("Decline")
                            enabled: !inviteRow.answered
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                inviteRow.answered = true;
                                matrixApi.declineInvite(inviteRow.roomId);
                            }
                        }
                        Button {
                            text: inviteRow.answered ? qsTr("Please wait") : qsTr("Accept")
                            enabled: !inviteRow.answered
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                inviteRow.answered = true;
                                matrixApi.acceptInvite(inviteRow.roomId);
                            }
                        }
                    }
                }
                Divider { topMargin: 0; bottomMargin: 0 }
            }
        },
        ComponentDefinition {
            id: searchResultDef
            Container {
                id: searchResult
                property string address: ""
                property variant page: newChatPage // that asked for it
                property alias name: resultName.text
                property alias detail: resultDetail.text
                horizontalAlignment: HorizontalAlignment.Fill
                topPadding: 16
                Label {
                    id: resultName
                    textFormat: TextFormat.Plain
                    textStyle.fontWeight: FontWeight.Bold
                    bottomMargin: 0
                }
                Label {
                    id: resultDetail
                    textFormat: TextFormat.Plain
                    textStyle.fontSize: FontSize.XSmall
                    textStyle.color: Color.create("#888888")
                    topMargin: 0
                }
                Divider { topMargin: 10; bottomMargin: 0 }
                gestureHandlers: [
                    // Only fills in the address. Starting a chat invites someone,
                    // which shouldn't happen by an accidental tap.
                    TapHandler {
                        onTapped: { searchResult.page.pick(searchResult.address); }
                    }
                ]
            }
        },
        Sheet {
            id: newChatSheet
            content: Page {
                id: newChatPage
                property bool people: true
                property bool busy: false
                property string typed: ""
                // A full address can be used as it is, anything else is searched for
                property bool complete: isAddress(typed)

                function isAddress(text) {
                    var t = text.replace(/^\s+/, "").replace(/\s+$/, "");
                    if (t.indexOf("matrix.to/#/") >= 0) return true;
                    if (people && matrixApi.isPersonAddress(t)) return true;
                    return /^[@#][^:\s]+:\S+$/.test(t) || /^!\S+$/.test(t);
                }

                function show(forPeople) {
                    people = forPeople;
                    busy = false;
                    newChatField.text = "";
                    typed = "";
                    newChatStatus.text = "";
                    resultList.removeAll();
                    newChatSheet.open();
                }

                function pick(address) {
                    newChatField.text = address;
                    typed = address;
                    newChatStatus.text = "";
                    resultList.removeAll();
                }

                function showResults(results) {
                    resultList.removeAll();
                    for (var i = 0; i < results.length; i++) {
                        var row = searchResultDef.createObject();
                        row.address = results[i].address;
                        row.name = results[i].name;
                        row.detail = results[i].detail;
                        resultList.add(row);
                    }
                }

                function go() {
                    if (busy || typed.replace(/\s/g, "") === "") return;
                    busy = true;
                    newChatStatus.text = "";
                    if (complete) {
                        if (people) matrixApi.startDirectChat(typed);
                        else matrixApi.joinRoom(typed);
                    } else {
                        if (people) matrixApi.searchPeople(typed);
                        else matrixApi.searchRooms(typed);
                    }
                }

                titleBar: TitleBar {
                    title: newChatPage.people ? qsTr("New DM") : qsTr("Join Room")
                    dismissAction: ActionItem {
                        title: qsTr("Cancel")
                        onTriggered: { newChatSheet.close(); }
                    }
                }
                ScrollView {
                    Container {
                        topPadding: 40; leftPadding: 30; rightPadding: 30; bottomPadding: 40
                        Label {
                            text: newChatPage.people && matrixApi.usesPins
                                ? qsTr("Enter someone's PIN, like 2BF1C34A, their address if they are on another server, or a name to search for.")
                                : newChatPage.people
                                ? qsTr("Enter someone's address, like @name:example.org, or a name to search for.")
                                : qsTr("Enter a room's address, like #room:example.org, paste a matrix.to link, or search for public rooms on your server.")
                            multiline: true; bottomMargin: 20
                        }
                        TextField {
                            id: newChatField
                            hintText: !newChatPage.people ? "#room:example.org" : matrixApi.usesPins ? "2BF1C34A" : "@name:example.org"
                            enabled: !newChatPage.busy
                            // The text property lags behind while typing, so track both signals
                            onTextChanging: { newChatPage.typed = text; }
                            onTextChanged: { newChatPage.typed = text; }
                            input {
                                flags: TextInputFlag.AutoCapitalizationOff | TextInputFlag.AutoCorrectionOff | TextInputFlag.PredictionOff | TextInputFlag.SpellCheckOff | TextInputFlag.AutoPeriodOff | TextInputFlag.WordSubstitutionOff
                                submitKey: SubmitKey.Go
                                onSubmitted: { newChatPage.go(); }
                            }
                            bottomMargin: 20
                        }
                        Button {
                            text: !newChatPage.complete ? qsTr("Search") : newChatPage.people ? qsTr("Start chat") : qsTr("Join room")
                            enabled: !newChatPage.busy
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { newChatPage.go(); }
                        }
                        ActivityIndicator {
                            running: newChatPage.busy; visible: newChatPage.busy
                            horizontalAlignment: HorizontalAlignment.Center; topMargin: 20
                        }
                        Label {
                            id: newChatStatus
                            visible: text !== ""
                            textStyle.color: Color.Red
                            textStyle.fontSize: FontSize.Small; multiline: true; topMargin: 20
                        }
                        Container {
                            id: resultList
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 20
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            // Someone who is invited to a new room
            id: guestDef
            Container {
                id: guest
                property string userId: ""
                property alias name: guestName.text
                horizontalAlignment: HorizontalAlignment.Fill
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                topPadding: 8; bottomPadding: 8
                Container {
                    verticalAlignment: VerticalAlignment.Center
                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                    Label {
                        id: guestName
                        textFormat: TextFormat.Plain
                        bottomMargin: 0
                    }
                    Label {
                        text: guest.userId
                        textFormat: TextFormat.Plain
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: Color.create("#888888")
                        topMargin: 0
                    }
                }
                Button {
                    text: qsTr("Remove")
                    preferredWidth: 200
                    verticalAlignment: VerticalAlignment.Center
                    // Hidden now and removed when the page opens again, as taking a control away
                    // while its tap is handled can crash the app
                    onClicked: { guest.visible = false; }
                }
            }
        },
        Sheet {
            id: newRoomSheet
            // Or the answer to a search in New DM would end up here
            onClosed: { newRoomPage.looking = false; }
            content: Page {
                id: newRoomPage
                property bool busy: false       // creating it
                property bool looking: false    // for someone to invite
                property string typedName: ""
                property string typedPerson: ""

                function show() {
                    busy = false;
                    looking = false;
                    newRoomName.text = "";
                    typedName = "";
                    newRoomPerson.text = "";
                    typedPerson = "";
                    newRoomStatus.text = "";
                    newRoomEncrypted.checked = true;
                    newRoomResults.removeAll();
                    guestList.removeAll();
                    newRoomSheet.open();
                }

                function guests() {
                    var ids = [];
                    for (var i = 0; i < guestList.count(); i++) {
                        if (guestList.at(i).visible) ids.push(guestList.at(i).userId);
                    }
                    return ids;
                }

                function add() {
                    if (busy || looking || typedPerson.replace(/\s/g, "") === "") return;
                    looking = true;
                    newRoomStatus.text = "";
                    newRoomResults.removeAll();
                    if (matrixApi.isPersonAddress(typedPerson)) matrixApi.findPerson(typedPerson);
                    else matrixApi.searchPeople(typedPerson);
                }

                // A search result was tapped
                function pick(address) {
                    newRoomPerson.text = address;
                    typedPerson = address;
                    add();
                }

                function found(userId, name) {
                    if (!looking) return; // the page was opened again meanwhile
                    looking = false;
                    if (guests().indexOf(userId) < 0) {
                        var row = guestDef.createObject();
                        row.userId = userId;
                        row.name = name;
                        guestList.add(row);
                    }
                    newRoomPerson.text = "";
                    typedPerson = "";
                    newRoomPerson.requestFocus();
                }

                function showResults(results) {
                    newRoomResults.removeAll();
                    for (var i = 0; i < results.length; i++) {
                        var row = searchResultDef.createObject();
                        row.page = newRoomPage;
                        row.address = results[i].address;
                        row.name = results[i].name;
                        row.detail = results[i].detail;
                        newRoomResults.add(row);
                    }
                }

                function create() {
                    if (busy || looking) return;
                    // Otherwise they would be forgotten without a word
                    if (typedPerson.replace(/\s/g, "") !== "") {
                        newRoomStatus.text = qsTr("Tap Add for the person you typed, or clear the field.");
                        return;
                    }
                    busy = true;
                    newRoomStatus.text = "";
                    matrixApi.createRoom(typedName, guests(), newRoomEncrypted.checked);
                }

                titleBar: TitleBar {
                    title: qsTr("New Room")
                    dismissAction: ActionItem {
                        title: qsTr("Cancel")
                        onTriggered: { newRoomSheet.close(); }
                    }
                    acceptAction: ActionItem {
                        title: qsTr("Create")
                        enabled: !newRoomPage.busy && !newRoomPage.looking && newRoomPage.typedName.replace(/\s/g, "") !== ""
                        onTriggered: { newRoomPage.create(); }
                    }
                }
                ScrollView {
                    Container {
                        topPadding: 30; leftPadding: 30; rightPadding: 30; bottomPadding: 40
                        Label { text: qsTr("Name"); textStyle.fontSize: FontSize.Small; bottomMargin: 4 }
                        TextField {
                            id: newRoomName
                            hintText: qsTr("What is it about?")
                            enabled: !newRoomPage.busy
                            onTextChanging: { newRoomPage.typedName = text; }
                            onTextChanged: { newRoomPage.typedName = text; }
                            bottomMargin: 20
                        }
                        Label {
                            text: matrixApi.usesPins ? qsTr("Invite people by PIN, address or name") : qsTr("Invite people by address or name")
                            textStyle.fontSize: FontSize.Small
                            bottomMargin: 4
                        }
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            TextField {
                                id: newRoomPerson
                                hintText: matrixApi.usesPins ? "2BF1C34A" : "@name:example.org"
                                enabled: !newRoomPage.busy && !newRoomPage.looking
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onTextChanging: { newRoomPage.typedPerson = text; }
                                onTextChanged: { newRoomPage.typedPerson = text; }
                                input {
                                    flags: TextInputFlag.AutoCapitalizationOff | TextInputFlag.AutoCorrectionOff | TextInputFlag.PredictionOff | TextInputFlag.SpellCheckOff | TextInputFlag.AutoPeriodOff | TextInputFlag.WordSubstitutionOff
                                    submitKey: SubmitKey.Go
                                    onSubmitted: { newRoomPage.add(); }
                                }
                            }
                            Button {
                                text: matrixApi.isPersonAddress(newRoomPage.typedPerson) || newRoomPage.typedPerson === "" ? qsTr("Add") : qsTr("Search")
                                enabled: !newRoomPage.busy && !newRoomPage.looking
                                preferredWidth: 180
                                verticalAlignment: VerticalAlignment.Center
                                onClicked: { newRoomPage.add(); }
                            }
                        }
                        ActivityIndicator {
                            running: newRoomPage.busy || newRoomPage.looking; visible: running
                            horizontalAlignment: HorizontalAlignment.Center; topMargin: 10
                        }
                        Label {
                            id: newRoomStatus
                            visible: text !== ""
                            textStyle.color: Color.Red
                            textStyle.fontSize: FontSize.Small; multiline: true; topMargin: 10
                        }
                        Container {
                            id: newRoomResults
                            horizontalAlignment: HorizontalAlignment.Fill
                        }
                        Container {
                            id: guestList
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 10; bottomMargin: 20
                        }
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Label {
                                text: qsTr("Encrypted. This can't be turned off later.")
                                multiline: true
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ToggleButton {
                                id: newRoomEncrypted
                                checked: true
                                enabled: !newRoomPage.busy
                                verticalAlignment: VerticalAlignment.Center
                            }
                        }
                        Label {
                            text: qsTr("Only people who are invited can join. With just one other person, it is listed among your DMs.")
                            multiline: true
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.create("#888888")
                        }
                    }
                }
            }
        },
        SystemDialog {
            id: keysDialog
            title: qsTr("Encryption Keys")
            body: qsTr("The encryption keys of this account can't be opened, so it is not receiving messages. Nothing was deleted. Try again, or restart the phone.\n\nIf that doesn't help, log out and log in again. For your old messages you then need your recovery key.")
            confirmButton.label: qsTr("Try again")
            cancelButton.label: qsTr("Close")
            onFinished: {
                if (keysDialog.result === SystemUiResult.ConfirmButtonSelection) matrixApi.retryKeys();
            }
        },
        SystemDialog {
            id: replacedDialog // also for links to rooms
            property string address: ""
            property string name: ""
            property bool waiting: false
            title: qsTr("New Room")
            confirmButton.label: qsTr("Join")
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (replacedDialog.result !== SystemUiResult.ConfirmButtonSelection) return;
                waiting = true;
                matrixApi.joinRoom(address, name);
            }
        },
        SystemDialog {
            id: joinDialog
            property variant room: null
            confirmButton.label: qsTr("Join")
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (joinDialog.result !== SystemUiResult.ConfirmButtonSelection) return;
                browsePage.joining = true;
                browseStatus.text = "";
                matrixApi.joinRoom(room.address, room.name, room.space);
            }
        },
        Sheet {
            id: browseSheet
            content: Page {
                id: browsePage
                property bool loading: false
                property bool joining: false

                function show(spaceId) {
                    browseModel.clear();
                    browseStatus.text = "";
                    joining = false;
                    loading = true;
                    browseTitle.title = matrixApi.roomInfo(spaceId).displayName;
                    browseSheet.open();
                    matrixApi.browseSpace(spaceId);
                }

                titleBar: TitleBar {
                    id: browseTitle
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { browseSheet.close(); }
                    }
                }
                Container {
                    Container {
                        visible: browseStatus.text !== ""
                        topPadding: 20; bottomPadding: 20; leftPadding: 20; rightPadding: 20
                        Label {
                            id: browseStatus
                            text: ""
                            multiline: true
                        }
                    }
                    ActivityIndicator {
                        visible: browsePage.loading || browsePage.joining
                        running: visible
                        preferredWidth: 100; preferredHeight: 100
                        horizontalAlignment: HorizontalAlignment.Center
                    }
                    ListView {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        dataModel: ArrayDataModel { id: browseModel }
                        property variant emojiBase: rootPane.emojiStyle
                        property string accent: rootPane.accent
                        property string pressed: rootPane.accentTint("33")
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: browseItem
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(browseItem.ListItem.view.pressed) : Color.Transparent
                                    Container {
                                        topPadding: 16; bottomPadding: 16; leftPadding: 20; rightPadding: 20
                                        Label {
                                            text: ListItemData.name
                                            textFormat: TextFormat.Plain
                                            textStyle.base: browseItem.ListItem.view.emojiBase
                                            bottomMargin: 0
                                        }
                                        Label {
                                            text: (ListItemData.space ? qsTr("Space, ") : "") +
                                                  (ListItemData.members === 1 ? qsTr("%1 member").arg(ListItemData.members) : qsTr("%1 members").arg(ListItemData.members)) +
                                                  (ListItemData.canJoin ? "" : qsTr(", needs an invite"))
                                            textStyle.fontSize: FontSize.XSmall
                                            textStyle.color: Color.create("#888888")
                                            topMargin: 0; bottomMargin: 0
                                        }
                                        Label {
                                            visible: ListItemData.topic !== ""
                                            text: ListItemData.topic
                                            textFormat: TextFormat.Plain
                                            textStyle.base: browseItem.ListItem.view.emojiBase
                                            textStyle.fontSize: FontSize.Small
                                            topMargin: 4
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        onTriggered: {
                            var room = browseModel.data(indexPath);
                            if (browsePage.joining) return;
                            if (!room.canJoin) {
                                browseStatus.text = qsTr("Someone has to invite you to %1 first.").arg(room.name);
                                return;
                            }
                            joinDialog.room = room;
                            joinDialog.title = room.space ? qsTr("Join Space") : qsTr("Join Room");
                            joinDialog.body = qsTr("Join %1?").arg(room.name) + (room.topic !== "" ? "\n\n" + room.topic : "");
                            joinDialog.show();
                        }
                    }
                }
            }
        },
        Sheet {
            id: backgroundSheet
            onOpened: { themePage.showOwn(); }
            content: Page {
                id: themePage
                property real paneWidth: 720
                // For the preview, as in the newest chat
                property string ownName: ""
                property string ownFaceUrl: ""
                property string ownFacePath: ""

                function showOwn() {
                    var rooms = matrixApi.loadRooms();
                    if (rooms.length > 0) {
                        ownName = matrixApi.memberName(rooms[0].roomId, matrixApi.userId);
                        ownFaceUrl = matrixApi.memberAvatar(rooms[0].roomId, matrixApi.userId);
                    } else {
                        ownName = matrixApi.userId.substring(1).split(":")[0];
                        ownFaceUrl = "";
                    }
                    ownFacePath = ownFaceUrl !== "" ? matrixApi.localMediaUrl(ownFaceUrl) : "";
                }

                titleBar: TitleBar {
                    title: qsTr("Chat Theme")
                    dismissAction: ActionItem {
                        title: qsTr("Done")
                        onTriggered: { backgroundSheet.close(); }
                    }
                }
                Container {
                    // The preview stays in place, to see what the choices below it do
                    Container {
                        layout: DockLayout {}
                        horizontalAlignment: HorizontalAlignment.Fill
                        // Always the same, so that the page doesn't move with the style
                        preferredHeight: rootPane.compact ? 300 : 420
                        minHeight: rootPane.compact ? 300 : 420
                        maxHeight: rootPane.compact ? 300 : 420
                        background: rootPane.wall
                        attachedObjects: [
                            LayoutUpdateHandler {
                                onLayoutFrameChanged: {
                                    if (layoutFrame.width > 0) themePage.paneWidth = layoutFrame.width;
                                }
                            }
                        ]
                        ImageView {
                            visible: chatBackground.photo !== ""
                            imageSource: chatBackground.photo
                            scalingMethod: ScalingMethod.AspectFill
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill
                        }
                        Container {
                            visible: chatBackground.photo !== ""
                            background: rootPane.wall
                            opacity: rootPane.photoDimming
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill
                        }
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Center
                            MessagePreview {
                                name: "Anna"
                                text: qsTr("How does this look? \uD83D\uDE00")
                                time: qsTr("10:24 AM")
                                nativeStyle: rootPane.nativeStyle
                                dark: rootPane.dark
                                compact: rootPane.compact
                                art: rootPane.art
                                paneWidth: themePage.paneWidth
                                emojiBase: rootPane.emojiStyle
                                ownMetaColor: Color.create(rootPane.dark ? chatBackground.metaDark : chatBackground.metaLight)
                            }
                            MessagePreview {
                                isOwn: true
                                name: themePage.ownName
                                facePath: themePage.ownFacePath
                                text: qsTr("Easy to read \uD83D\uDC4D")
                                time: qsTr("10:25 AM")
                                nativeStyle: rootPane.nativeStyle
                                dark: rootPane.dark
                                compact: rootPane.compact
                                art: rootPane.art
                                paneWidth: themePage.paneWidth
                                emojiBase: rootPane.emojiStyle
                                ownMetaColor: Color.create(rootPane.dark ? chatBackground.metaDark : chatBackground.metaLight)
                            }
                        }
                        ActivityIndicator {
                            visible: chatBackground.busy
                            running: chatBackground.busy
                            preferredWidth: 120; preferredHeight: 120
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                        }
                    }

                    ScrollView {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        scrollViewProperties.scrollMode: ScrollMode.Vertical
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            topPadding: 30; bottomPadding: 30; leftPadding: 20; rightPadding: 20
                            Label {
                                text: qsTr("Messages")
                                textStyle.fontWeight: FontWeight.Bold
                            }
                            SegmentedControl {
                                id: styleChoice
                                focusAutoShow: FocusAutoShow.None // or the page scrolls to it when it is tapped
                                // It may select something by itself while the page is made
                                property bool ready: false
                                horizontalAlignment: HorizontalAlignment.Fill
                                Option { text: qsTr("Native") }
                                Option { text: qsTr("Modern") }
                                onSelectedIndexChanged: {
                                    if (ready && selectedIndex >= 0) chatBackground.setModern(selectedIndex === 1);
                                }
                            }
                            Label {
                                text: qsTr("Emoji")
                                textStyle.fontWeight: FontWeight.Bold
                                topMargin: 30
                            }
                            SegmentedControl {
                                id: emojiChoice
                                focusAutoShow: FocusAutoShow.None // or the page scrolls to it when it is tapped
                                property bool ready: false
                                property variant fonts: ["noto", "twemoji"]
                                horizontalAlignment: HorizontalAlignment.Fill
                                Option { text: "Google" }
                                Option { text: "Twemoji" }
                                onSelectedIndexChanged: {
                                    if (ready && selectedIndex >= 0) chatBackground.setEmojiFont(fonts[selectedIndex]);
                                }
                            }
                            Label {
                                text: "\uD83D\uDE00 \uD83D\uDE02 \uD83D\uDE0D \uD83D\uDC4D \uD83C\uDF89 \uD83D\uDC3B \uD83C\uDF55 \uD83D\uDE97"
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.fontSize: FontSize.XLarge
                                horizontalAlignment: HorizontalAlignment.Center
                            }
                            Container {
                                id: emojiFonts
                                visible: false
                            }
                            Label {
                                text: qsTr("Titles, messages, buttons and tabs")
                                textStyle.fontWeight: FontWeight.Bold
                                topMargin: 30
                            }
                            Container {
                                id: themeRow1
                                horizontalAlignment: HorizontalAlignment.Fill
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            }
                            Container {
                                id: themeRow2
                                horizontalAlignment: HorizontalAlignment.Fill
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            }
                            Label {
                                text: qsTr("Background")
                                textStyle.fontWeight: FontWeight.Bold
                                topMargin: 30
                            }
                            Container {
                                id: swatchRow1
                                horizontalAlignment: HorizontalAlignment.Fill
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            }
                            Container {
                                id: swatchRow2
                                horizontalAlignment: HorizontalAlignment.Fill
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            }
                            Button {
                                text: chatBackground.busy ? qsTr("Preparing photo...") : qsTr("Choose a photo")
                                enabled: !chatBackground.busy
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 30
                                onClicked: { backgroundPicker.open(); }
                            }
                            Label {
                                text: qsTr("Photos are dimmed to keep messages readable. The theme is used in all chats of this account, and only you can see it.")
                                multiline: true
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: Color.create("#888888")
                                topMargin: 20
                            }
                        }
                    }
                }
                onCreationCompleted: {
                    styleChoice.selectedIndex = chatBackground.modern ? 1 : 0;
                    styleChoice.ready = true;
                    emojiChoice.selectedIndex = Math.max(0, emojiChoice.fonts.indexOf(chatBackground.emojiFont));
                    emojiChoice.ready = true;
                    chatBackground.emojiFontChanged.connect(function() {
                        rootPane.showEmojiFont();
                        emojiChoice.selectedIndex = Math.max(0, emojiChoice.fonts.indexOf(chatBackground.emojiFont));
                    });
                    rootPane.showEmojiFont();
                    matrixApi.mediaDownloaded.connect(function(mxc, localPath) {
                        if (themePage.ownFaceUrl !== "" && mxc === themePage.ownFaceUrl) themePage.ownFacePath = localPath;
                    });
                    matrixApi.memberNameChanged.connect(function(roomId, userId) {
                        // Only once the page was opened
                        if (userId === matrixApi.userId && themePage.ownName !== "") themePage.showOwn();
                    });
                    // Another account may have another style
                    chatBackground.themeChanged.connect(function() {
                        styleChoice.selectedIndex = chatBackground.modern ? 1 : 0;
                    });
                    var themes = chatBackground.themes();
                    for (var t = 0; t < themes.length; t++) {
                        var theme = swatchDef.createObject();
                        theme.name = themes[t].name;
                        theme.accent = themes[t].accent;
                        (t < 4 ? themeRow1 : themeRow2).add(theme);
                    }
                    for (var i = 0; i < rootPane.wallColors.length; i++) {
                        var swatch = swatchDef.createObject();
                        swatch.name = rootPane.wallColors[i][0];
                        (i < 4 ? swatchRow1 : swatchRow2).add(swatch);
                    }
                    chatBackground.failed.connect(function(message) {
                        sendFailedToast.body = message;
                        sendFailedToast.show();
                    });
                }
            }
        },
        Sheet {
            id: recoverySheet
            // Don't leave the key sitting in the text field
            onClosed: { recoveryKeyField.text = ""; recoveryStatus.text = ""; }
            content: Page {
                id: recoveryPage
                property bool busy: false
                property string typedKey: ""

                titleBar: TitleBar {
                    title: qsTr("Recovery Key")
                    dismissAction: ActionItem {
                        title: qsTr("Cancel")
                        enabled: !recoveryPage.busy
                        onTriggered: { recoverySheet.close(); }
                    }
                }
                ScrollView {
                    Container {
                        topPadding: 40; leftPadding: 30; rightPadding: 30; bottomPadding: 40
                        Label {
                            text: qsTr("Enter the recovery key you saved when you set up key backup in Element. Older versions call it a Security Key.")
                            multiline: true; bottomMargin: 30
                        }
                        TextArea {
                            id: recoveryKeyField
                            hintText: "EsTc 1234 5678 ..."
                            enabled: !recoveryPage.busy
                            // The text property lags behind while typing, so track both signals
                            onTextChanging: { recoveryPage.typedKey = text; }
                            onTextChanged: { recoveryPage.typedKey = text; }
                            // Case matters, so the keyboard must not change anything
                            input.flags: TextInputFlag.AutoCapitalizationOff | TextInputFlag.AutoCorrectionOff | TextInputFlag.PredictionOff | TextInputFlag.SpellCheckOff | TextInputFlag.AutoPeriodOff | TextInputFlag.WordSubstitutionOff
                            bottomMargin: 20
                        }
                        Button {
                            text: recoveryPage.busy ? qsTr("Restoring...") : qsTr("Restore")
                            enabled: !recoveryPage.busy
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: {
                                recoveryStatus.text = "";
                                recoveryPage.busy = true;
                                matrixApi.restoreKeyBackup(recoveryPage.typedKey);
                            }
                        }
                        ActivityIndicator {
                            running: recoveryPage.busy; visible: recoveryPage.busy
                            horizontalAlignment: HorizontalAlignment.Center; topMargin: 20
                        }
                        Label {
                            id: recoveryStatus
                            visible: text !== ""
                            textStyle.color: Color.Red
                            textStyle.fontSize: FontSize.Small; multiline: true; topMargin: 20
                        }
                    }
                }
            }
        },
        // The other one is loaded when it is chosen, see showEmojiFont()
        EmojiStyle {
            id: googleEmoji
        },
        ComponentDefinition {
            id: twemojiDef
            Container {
                property variant style: twemojiStyle.style
                attachedObjects: [ EmojiTwemoji { id: twemojiStyle } ]
            }
        },
        SystemToast {
            id: sendFailedToast
        },
        SystemDialog {
            id: logoutDialog
            property string userId: ""
            title: qsTr("Log Out")
            confirmButton.label: qsTr("Log out")
            cancelButton.label: qsTr("Cancel")

            function ask() {
                userId = matrixApi.userId;
                var unsaved = matrixApi.recoveryKey !== "" ? matrixApi.keysNotBackedUp() : 0;
                body = qsTr("Log out %1? Its messages and encryption keys will be deleted from this phone, and your other devices will no longer list this session.").arg(userId) +
                       (unsaved > 0 ? (unsaved === 1 ? qsTr("\n\n%1 message key is not in your key backup yet. The messages they are for may stay locked for good. Settings shows when all are backed up.").arg(unsaved) : qsTr("\n\n%1 message keys are not in your key backup yet. The messages they are for may stay locked for good. Settings shows when all are backed up.").arg(unsaved))
                        : matrixApi.recoveryKey !== "" ? ""
                        : qsTr("\n\nThis phone has no recovery key for this account. Unless you have the key yourself, or another device that is logged in, you will not be able to read your old encrypted messages again."));
                show();
            }

            onFinished: {
                // The Hub may have switched to another account meanwhile
                if (logoutDialog.result === SystemUiResult.ConfirmButtonSelection &&
                    logoutDialog.userId === matrixApi.userId) {
                    matrixApi.logout();
                }
            }
        },
        SystemDialog {
            id: saveContactDialog
            title: qsTr("Save Contact")
            body: qsTr("Add their Matrix address to someone who is in the phone's contacts, or make a new contact?")
            confirmButton.label: qsTr("New")
            customButton.label: qsTr("Add to...")
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (saveContactDialog.result === SystemUiResult.ConfirmButtonSelection)
                    phoneBook.add(personPage.userId, personName.text);
                else if (saveContactDialog.result === SystemUiResult.CustomButtonSelection)
                    phoneBook.chooseFor(personPage.userId);
            }
        },
        // Our own status: an emoji, a text, or both
        Sheet {
            id: statusSheet
            content: Page {
                id: statusPage
                property string emojiKey: ""
                property string typed: ""

                function show() {
                    var status = matrixApi.ownStatus();
                    emojiKey = status.emoji;
                    typed = status.text;
                    statusText.text = status.text;
                    statusGrid.start();
                    statusSheet.open();
                }

                titleBar: TitleBar {
                    title: qsTr("Your Status")
                    dismissAction: ActionItem {
                        title: qsTr("Cancel")
                        onTriggered: { statusSheet.close(); }
                    }
                    acceptAction: ActionItem {
                        title: qsTr("Save")
                        onTriggered: {
                            matrixApi.setOwnStatus(statusPage.emojiKey, statusPage.typed);
                            statusSheet.close();
                        }
                    }
                }
                Container {
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        leftPadding: 20; rightPadding: 20; topPadding: 16
                        // Tapping it takes the emoji away
                        Container {
                            layout: DockLayout {}
                            preferredWidth: 90; preferredHeight: 90
                            verticalAlignment: VerticalAlignment.Center
                            ImageView {
                                visible: statusPage.emojiKey === ""
                                imageSource: "asset:///images/btn_emoji.png"
                                preferredWidth: 72; preferredHeight: 72
                                opacity: 0.5
                                horizontalAlignment: HorizontalAlignment.Center
                                verticalAlignment: VerticalAlignment.Center
                            }
                            Label {
                                text: statusPage.emojiKey
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.fontSize: FontSize.XLarge
                                horizontalAlignment: HorizontalAlignment.Center
                                verticalAlignment: VerticalAlignment.Center
                            }
                            gestureHandlers: [
                                TapHandler { onTapped: { statusPage.emojiKey = ""; } }
                            ]
                        }
                        TextField {
                            id: statusText
                            hintText: qsTr("What are you up to?")
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onTextChanging: { statusPage.typed = text; }
                            onTextChanged: { statusPage.typed = text; }
                        }
                        Button {
                            text: qsTr("Clear")
                            enabled: statusPage.emojiKey !== "" || statusPage.typed !== ""
                            preferredWidth: 160
                            verticalAlignment: VerticalAlignment.Center
                            onClicked: {
                                statusPage.emojiKey = "";
                                statusPage.typed = "";
                                statusText.text = "";
                            }
                        }
                    }
                    Label {
                        text: qsTr("Anyone can see it. Tap the emoji to take it away.")
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: Color.create("#888888")
                    }
                    EmojiGrid {
                        id: statusGrid
                        emojiBase: rootPane.emojiStyle
                        font: chatBackground.emojiFont
                        pressed: rootPane.accentTint("33")
                        onPicked: { statusPage.emojiKey = key; }
                    }
                }
            }
        },
        SystemPrompt {
            id: invitePrompt
            title: qsTr("Invite Someone")
            body: matrixApi.usesPins ? qsTr("Enter their PIN, like 2BF1C34A, or their address if they are on another server") : qsTr("Enter their address, like @name:example.org")
            confirmButton.label: qsTr("Invite")
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (invitePrompt.result === SystemUiResult.ConfirmButtonSelection)
                    matrixApi.inviteToRoom(detailsPage.roomId, invitePrompt.inputFieldTextEntry());
            }
        },
        SystemDialog {
            id: blockDialog
            property string userId: ""
            property bool blocked: false    // they are now
            cancelButton.label: qsTr("Cancel")

            function ask(id) {
                userId = id;
                blocked = matrixApi.isBlocked(id);
                title = blocked ? qsTr("Unblock") : qsTr("Block");
                confirmButton.label = blocked ? qsTr("Unblock") : qsTr("Block");
                body = blocked ? qsTr("Show messages and invites from %1 again?").arg(id)
                     : qsTr("Block %1? You won't see their messages and invites any more, in any chat. They are not told, and can still read what you write in rooms you share.").arg(id);
                show();
            }

            onFinished: {
                if (blockDialog.result === SystemUiResult.ConfirmButtonSelection) matrixApi.setBlocked(userId, !blocked);
            }
        },
        SystemPrompt {
            id: reportPrompt
            property string roomId: ""
            property string eventId: ""     // empty to report the room
            confirmButton.label: qsTr("Report")
            cancelButton.label: qsTr("Cancel")

            function ask(room, event) {
                roomId = room;
                eventId = event;
                title = event !== "" ? qsTr("Report Message") : qsTr("Report Room");
                body = qsTr("What is wrong with it? This goes to the admins of your server.") +
                       (matrixApi.roomEncryption(room) === "encrypted" ? qsTr(" They can't read encrypted messages, so say what it is about.") : "");
                inputField.defaultText = "";
                show();
            }

            onFinished: {
                if (reportPrompt.result === SystemUiResult.ConfirmButtonSelection)
                    matrixApi.report(roomId, eventId, reportPrompt.inputFieldTextEntry());
            }
        },
        Sheet {
            id: blockedSheet
            content: Page {
                id: blockedPage

                function show() {
                    fill();
                    blockedSheet.open();
                }

                function fill() {
                    var users = matrixApi.blockedUsers();
                    blockedModel.clear();
                    for (var i = 0; i < users.length; i++) blockedModel.append({ userId: users[i] });
                    blockedNote.text = users.length === 0 ? qsTr("You haven't blocked anyone.") : qsTr("Tap someone to unblock them.");
                }

                titleBar: TitleBar {
                    title: qsTr("Blocked People")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { blockedSheet.close(); }
                    }
                }
                Container {
                    Label {
                        id: blockedNote
                        text: ""
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.color: Color.create("#888888")
                    }
                    ListView {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        dataModel: ArrayDataModel { id: blockedModel }
                        property string pressed: rootPane.accentTint("33")
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: blockedItem
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(blockedItem.ListItem.view.pressed) : Color.Transparent
                                    Container {
                                        topPadding: 20; bottomPadding: 20; leftPadding: 20; rightPadding: 20
                                        Label {
                                            text: ListItemData.userId
                                            textFormat: TextFormat.Plain
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        onTriggered: { blockDialog.ask(blockedModel.data(indexPath).userId); }
                    }
                }
            }
        },
        // Someone else's profile
        Sheet {
            id: personSheet
            onOpened: { personPage.clockOn = true; personPage.refreshLocalTime(); }
            onClosed: { personPage.clockOn = false; }
            content: Page {
                id: personPage
                property string userId: ""
                property string roomId: ""      // where their name and picture are from
                property string faceUrl: ""
                property bool blocked: false
                property bool waiting: false    // for a chat with them
                property string status: ""
                property string phoneName: ""   // in the phone's contacts, if they are there
                property string devices: ""     // how many, and whether they are verified
                property string pronouns: ""    // from their profile, if they set it
                property string timeZone: ""    // IANA name, from their profile
                property string localTime: ""   // their time now, kept fresh while open
                property bool clockOn: false

                function show(room, id, name) {
                    if (id === "" || id === matrixApi.userId) return;
                    roomId = room;
                    userId = id;
                    blocked = matrixApi.isBlocked(id);
                    status = matrixApi.statusMessage(id);
                    pronouns = matrixApi.pronouns(id);
                    timeZone = matrixApi.timeZoneName(id);
                    refreshLocalTime();
                    phoneBook.refresh();
                    phoneName = phoneBook.nameOf(id);
                    devices = matrixApi.deviceText(id);
                    showLook();
                    if (name) personName.text = name;
                    personSheet.open();
                }

                function showLook() {
                    personName.text = matrixApi.memberName(roomId, userId);
                    faceUrl = matrixApi.memberAvatar(roomId, userId);
                    showFace(faceUrl !== "" ? matrixApi.localMediaUrl(faceUrl) : "");
                }

                function showFace(path) {
                    personPicture.imageSource = path !== "" ? path : "asset:///images/default_avatar.png";
                }

                // Their local time, kept fresh while the sheet is open. Cascades has no
                // timer for QML, so this chains accountService.wait().
                function refreshLocalTime() {
                    localTime = timeZone !== "" ? matrixApi.localTime(userId, new Date().getTime()) : "";
                    if (clockOn) accountService.wait(20000, "profile clock");
                }

                onCreationCompleted: {
                    accountService.waited.connect(function(what) {
                        if (what === "profile clock" && clockOn) refreshLocalTime();
                    });
                }

                titleBar: TitleBar {
                    title: qsTr("Profile")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { personSheet.close(); }
                    }
                }
                ScrollView {
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 30; bottomPadding: 40; leftPadding: 30; rightPadding: 30
                        ImageView {
                            id: personPicture
                            preferredWidth: 180; preferredHeight: 180
                            scalingMethod: ScalingMethod.AspectFill
                            horizontalAlignment: HorizontalAlignment.Center
                        }
                        Label {
                            id: personName
                            multiline: true
                            textFormat: TextFormat.Plain
                            textStyle.base: rootPane.emojiStyle
                            textStyle.fontSize: FontSize.XLarge
                            textStyle.textAlign: TextAlign.Center
                            horizontalAlignment: HorizontalAlignment.Center
                            bottomMargin: 0
                        }
                        // Names can be made up, the address can't
                        Label {
                            text: personPage.userId
                            multiline: true
                            textFormat: TextFormat.Plain
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#888888")
                            textStyle.textAlign: TextAlign.Center
                            horizontalAlignment: HorizontalAlignment.Center
                            topMargin: 0
                        }
                        Label {
                            visible: personPage.status !== "" && !personPage.blocked
                            text: personPage.status
                            multiline: true
                            textFormat: TextFormat.Plain
                            textStyle.base: rootPane.emojiStyle
                            textStyle.textAlign: TextAlign.Center
                            horizontalAlignment: HorizontalAlignment.Center
                            topMargin: 20
                        }
                        Label {
                            visible: personPage.pronouns !== "" && !personPage.blocked
                            text: personPage.pronouns
                            multiline: true
                            textFormat: TextFormat.Plain
                            textStyle.base: rootPane.emojiStyle
                            textStyle.textAlign: TextAlign.Center
                            horizontalAlignment: HorizontalAlignment.Center
                            topMargin: 8
                        }
                        Label {
                            visible: personPage.timeZone !== "" && !personPage.blocked
                            text: personPage.timeZone + (personPage.localTime !== "" ? " · " + personPage.localTime : "")
                            textFormat: TextFormat.Plain
                            textStyle.textAlign: TextAlign.Center
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#888888")
                            horizontalAlignment: HorizontalAlignment.Center
                            topMargin: 8
                        }
                        Label {
                            visible: personPage.blocked
                            text: qsTr("You have blocked them.")
                            textStyle.fontSize: FontSize.Small
                            horizontalAlignment: HorizontalAlignment.Center
                        }
                        Button {
                            visible: !personPage.blocked
                            enabled: !personPage.waiting
                            text: qsTr("Send a message")
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 40
                            onClicked: {
                                personPage.waiting = true;
                                matrixApi.startDirectChat(personPage.userId);
                            }
                        }
                        Label {
                            visible: personPage.devices !== ""
                            text: personPage.devices
                            multiline: true
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#888888")
                            textStyle.textAlign: TextAlign.Center
                            horizontalAlignment: HorizontalAlignment.Center
                            topMargin: 20
                        }
                        Label {
                            visible: personPage.phoneName !== ""
                            text: qsTr("In the phone's contacts as %1").arg(personPage.phoneName)
                            multiline: true
                            textFormat: TextFormat.Plain
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#888888")
                            horizontalAlignment: HorizontalAlignment.Center
                            topMargin: 20
                        }
                        Button {
                            visible: personPage.phoneName === "" && !personPage.blocked
                            text: qsTr("Save in the phone's contacts")
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 20
                            onClicked: { saveContactDialog.show(); }
                        }
                        Button {
                            text: personPage.blocked ? qsTr("Unblock") : qsTr("Block")
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 20
                            onClicked: { blockDialog.ask(personPage.userId); }
                        }
                    }
                }
            }
        },
        Sheet {
            id: detailsSheet
            onOpened: { detailsPage.partnerClockOn = true; detailsPage.partnerClock(); }
            onClosed: { roomLook.stop(); detailsPage.partnerClockOn = false; }
            content: Page {
                id: detailsPage
                property string roomId: ""
                property bool direct: false
                property bool loading: false
                property bool canInvite: false
                property bool fillingMode: false
                property double mutedUntil: 0
                property int memberCount: 0
                property string partnerId: ""   // the other person in a direct chat
                property bool blocked: false    // they are
                property string partnerStatus: ""   // their profile fields, in a direct chat
                property string partnerPronouns: ""
                property string partnerTimeZone: ""
                property string partnerLocalTime: ""
                property bool partnerClockOn: false

                function show(chat) {
                    roomId = chat.roomId;
                    direct = matrixApi.isDirectChat(roomId);
                    loading = true;
                    canInvite = false;
                    memberCount = 0;
                    partnerId = "";
                    partnerStatus = "";
                    partnerPronouns = "";
                    partnerTimeZone = "";
                    partnerLocalTime = "";
                    blocked = false;
                    memberModel.clear();
                    detailsName.text = chat.roomName !== "" ? chat.roomName : chat.roomId;
                    detailsPicture.imageSource = chat.avatarPath !== "" ? chat.avatarPath
                                                                        : "asset:///images/default_avatar.png";
                    detailsTopic.text = "";
                    detailsAddress.text = "";
                    detailsProblem.text = "";
                    detailsEncryption.text = chat.encryption === "encrypted" ? qsTr("Messages here are encrypted.")
                                           : chat.encryption === "plain" ? qsTr("Messages here are not encrypted.") : "";
                    showMode();
                    detailsTabs.selectedIndex = 0;
                    detailsSheet.open();
                    matrixApi.loadRoomDetails(roomId);
                }

                function showMode() {
                    if (roomId === "") return;
                    fillingMode = true;
                    modeGroup.selectedIndex = ["all", "mentions", "none"].indexOf(matrixApi.notificationMode(roomId));
                    fillingMode = false;
                    mutedUntil = matrixApi.mutedUntil(roomId);
                }

                // The other person's status, pronouns and time zone, for a direct chat.
                // Read when the details arrive, and again when the profile changes.
                function refreshPartner() {
                    if (!direct || partnerId === "") {
                        partnerStatus = "";
                        partnerPronouns = "";
                        partnerTimeZone = "";
                        partnerLocalTime = "";
                        return;
                    }
                    partnerStatus = matrixApi.statusMessage(partnerId);
                    partnerPronouns = matrixApi.pronouns(partnerId);
                    partnerTimeZone = matrixApi.timeZoneName(partnerId);
                    partnerLocalTime = partnerTimeZone !== "" ? matrixApi.localTime(partnerId, new Date().getTime()) : "";
                }

                // Their local time, kept fresh while the sheet is open. Cascades has no
                // timer for QML, so this chains accountService.wait().
                function partnerClock() {
                    partnerLocalTime = partnerTimeZone !== "" && partnerId !== ""
                        ? matrixApi.localTime(partnerId, new Date().getTime()) : "";
                    if (partnerClockOn) accountService.wait(20000, "details clock");
                }

                onCreationCompleted: {
                    accountService.waited.connect(function(what) {
                        if (what === "details clock" && partnerClockOn) partnerClock();
                    });
                    matrixApi.statusChanged.connect(function(userId) {
                        if (userId === partnerId) refreshPartner();
                    });
                }

                function fill(details) {
                    loading = false;
                    canInvite = details.canInvite;
                    detailsTopic.text = details.topic;
                    detailsProblem.text = details.problem;
                    detailsAddress.text = details.address;
                    var members = details.members;
                    memberCount = members.length;
                    memberModel.clear();
                    for (var i = 0; i < members.length; i++) {
                        memberModel.append(members[i]);
                        // The other person is what matters here
                        if (direct && !members[i].own) {
                            detailsAddress.text = members[i].userId;
                            partnerId = members[i].userId;
                            blocked = matrixApi.isBlocked(partnerId);
                        }
                    }
                    refreshPartner();
                }

                titleBar: TitleBar {
                    title: detailsPage.direct ? qsTr("Chat Details") : qsTr("Room Details")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { detailsSheet.close(); }
                    }
                }
                ScrollView {
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 30; bottomPadding: 40; leftPadding: 30; rightPadding: 30
                        SegmentedControl {
                            id: detailsTabs
                            horizontalAlignment: HorizontalAlignment.Fill
                            Option { text: qsTr("Details") }
                            Option { text: qsTr("Your look") }
                            onSelectedIndexChanged: {
                                if (selectedIndex === 1 && detailsPage.roomId !== "") roomLook.load(detailsPage.roomId);
                                else roomLook.stop();
                            }
                        }
                        LookEditor {
                            id: roomLook
                            visible: detailsTabs.selectedIndex === 1
                            topMargin: 20
                            note: qsTr("This is how others see you in this chat. Everywhere else, you keep your usual look.")
                        }
                        Container {
                            visible: detailsTabs.selectedIndex !== 1
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: 20
                            ImageView {
                                id: detailsPicture
                                preferredWidth: 180; preferredHeight: 180
                                scalingMethod: ScalingMethod.AspectFill
                                horizontalAlignment: HorizontalAlignment.Center
                            }
                            Label {
                                id: detailsName
                                multiline: true
                                textStyle.fontSize: FontSize.XLarge
                                textStyle.textAlign: TextAlign.Center
                                horizontalAlignment: HorizontalAlignment.Center
                                bottomMargin: 0
                            }
                            Label {
                                id: detailsAddress
                                text: ""
                                visible: text !== ""
                                multiline: true
                                textFormat: TextFormat.Plain
                                textStyle.fontSize: FontSize.Small
                                textStyle.color: Color.create("#888888")
                                textStyle.textAlign: TextAlign.Center
                                horizontalAlignment: HorizontalAlignment.Center
                                topMargin: 0
                            }
                            // The other person's profile fields, in a direct chat
                            Label {
                                visible: detailsPage.partnerStatus !== "" && !detailsPage.blocked
                                text: detailsPage.partnerStatus
                                multiline: true
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.textAlign: TextAlign.Center
                                horizontalAlignment: HorizontalAlignment.Center
                                topMargin: 20
                            }
                            Label {
                                visible: detailsPage.partnerPronouns !== "" && !detailsPage.blocked
                                text: detailsPage.partnerPronouns
                                multiline: true
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.textAlign: TextAlign.Center
                                horizontalAlignment: HorizontalAlignment.Center
                                topMargin: 8
                            }
                            Label {
                                visible: detailsPage.partnerTimeZone !== "" && !detailsPage.blocked
                                text: detailsPage.partnerTimeZone + (detailsPage.partnerLocalTime !== "" ? " · " + detailsPage.partnerLocalTime : "")
                                textFormat: TextFormat.Plain
                                textStyle.fontSize: FontSize.Small
                                textStyle.color: Color.create("#888888")
                                textStyle.textAlign: TextAlign.Center
                                horizontalAlignment: HorizontalAlignment.Center
                                topMargin: 8
                            }
                            Label {
                                id: detailsTopic
                                text: ""
                                visible: text !== ""
                                multiline: true
                                autoSize.maxLineCount: 30
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                topMargin: 20
                            }
                            Label {
                                id: detailsEncryption
                                text: ""
                                visible: text !== ""
                                multiline: true
                                textStyle.fontSize: FontSize.Small
                                textStyle.color: Color.create("#888888")
                                topMargin: 20
                            }
                            Label {
                                text: qsTr("Notifications")
                                textStyle.fontWeight: FontWeight.Bold
                                topMargin: 40
                            }
                            RadioGroup {
                                id: modeGroup
                                Option { text: qsTr("All messages"); value: "all" }
                                Option { text: qsTr("Only mentions and replies to me"); value: "mentions" }
                                Option { text: qsTr("None"); value: "none" }
                                onSelectedIndexChanged: {
                                    if (detailsPage.fillingMode || selectedIndex < 0) return;
                                    matrixApi.setNotificationMode(detailsPage.roomId, ["all", "mentions", "none"][selectedIndex]);
                                }
                            }
                            Button {
                                text: detailsPage.mutedUntil > 0 ? qsTr("Muted until %1").arg(muteDialog.timeText(detailsPage.mutedUntil)) : qsTr("Mute for a while")
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 20
                                onClicked: { muteDialog.ask(detailsPage.roomId, detailsName.text); }
                            }
                            ActivityIndicator {
                                visible: detailsPage.loading
                                running: detailsPage.loading
                                preferredWidth: 100; preferredHeight: 100
                                horizontalAlignment: HorizontalAlignment.Center
                            }
                            Label {
                                id: detailsProblem
                                text: ""
                                visible: text !== ""
                                multiline: true
                                textStyle.color: Color.Red
                                textStyle.fontSize: FontSize.Small
                            }
                            Button {
                                text: qsTr("Search messages")
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 40
                                onClicked: { searchPage.show(detailsPage.roomId); }
                            }
                            Button {
                                visible: detailsPage.memberCount > 0
                                text: qsTr("Members (%1)").arg(detailsPage.memberCount)
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 20
                                onClicked: { membersSheet.open(); }
                            }
                            Button {
                                visible: detailsPage.canInvite
                                text: qsTr("Invite someone")
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 20
                                onClicked: {
                                    invitePrompt.inputField.defaultText = "";
                                    invitePrompt.show();
                                }
                            }
                            Button {
                                visible: detailsPage.partnerId !== ""
                                text: detailsPage.blocked ? qsTr("Unblock") : qsTr("Block")
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 20
                                onClicked: { blockDialog.ask(detailsPage.partnerId); }
                            }
                            Button {
                                text: detailsPage.direct ? qsTr("Report chat") : qsTr("Report room")
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 20
                                onClicked: { reportPrompt.ask(detailsPage.roomId, ""); }
                            }
                            Button {
                                text: detailsPage.direct ? qsTr("Leave chat") : qsTr("Leave room")
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: 20
                                onClicked: {
                                    leaveDialog.roomId = detailsPage.roomId;
                                    leaveDialog.title = qsTr("Leave Chat");
                                    leaveDialog.body = qsTr("Leave %1? Its messages will be removed from this phone, and you may need a new invite to come back.").arg(detailsName.text);
                                    leaveDialog.show();
                                }
                            }
                        }
                    }
                }
            }
        },
        Sheet {
            id: searchSheet
            content: Page {
                id: searchPage
                property string roomId: ""
                property string typed: ""
                property string searched: ""
                property bool busy: false
                property bool more: false

                function show(room) {
                    roomId = room;
                    typed = "";
                    searched = "";
                    busy = false;
                    more = false;
                    searchBox.text = "";
                    searchNote.text = "";
                    searchModel.clear();
                    searchSheet.open();
                    searchBox.requestFocus();
                }

                function go() {
                    if (typed.replace(/\s/g, "") === "") return;
                    searched = typed;
                    more = true;
                    showFound();
                    searchNote.text = foundText();
                    // A chat that the server can read is searched there right away
                    if (matrixApi.roomEncryption(roomId) === "plain") extend();
                }

                function showFound() {
                    var found = matrixApi.searchMessages(roomId, searched);
                    searchModel.clear();
                    for (var i = 0; i < found.length; i++) {
                        var kind = found[i].msgType;
                        searchModel.append({
                            eventId: found[i].eventId,
                            name: found[i].name,
                            time: rootPane.listTime(found[i].timestamp),
                            text: kind === "m.image" ? qsTr("Photo: %1").arg(excerpt(found[i].body)) : kind === "m.file" ? qsTr("File: %1").arg(excerpt(found[i].body)) : kind === "m.video" ? qsTr("Video: %1").arg(excerpt(found[i].body)) : excerpt(found[i].body)
                        });
                    }
                }

                // The part of a long message that has the text in it
                function excerpt(body) {
                    var line = body.replace(/\s+/g, " ");
                    var at = line.toLowerCase().indexOf(searched.replace(/^\s+|\s+$/g, "").toLowerCase());
                    var start = at > 40 ? line.indexOf(" ", at - 40) + 1 : 0;
                    return (start > 0 ? "..." : "") + line.substring(start, start + 140);
                }

                function foundText() {
                    var count = searchModel.size();
                    return count === 0 ? qsTr("Nothing found on this phone.") : count >= 100 ? qsTr("The newest 100:") : count === 1 ? qsTr("%1 message:").arg(count) : qsTr("%1 messages:").arg(count);
                }

                function extend() {
                    busy = true;
                    matrixApi.extendSearch(roomId, searched);
                }

                function extended(canGoOn, since, problem) {
                    if (!busy) return;
                    busy = false;
                    more = canGoOn;
                    showFound();
                    searchNote.text = problem !== "" ? problem
                                    : foundText() + (canGoOn ? qsTr("\nSearched back to %1.").arg(rootPane.listTime(since)) : "");
                }

                titleBar: TitleBar {
                    title: qsTr("Search Messages")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { searchSheet.close(); }
                    }
                }
                Container {
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 20; bottomPadding: 10; leftPadding: 20; rightPadding: 20
                        TextField {
                            id: searchBox
                            hintText: qsTr("Text to look for")
                            onTextChanging: { searchPage.typed = text; }
                            onTextChanged: { searchPage.typed = text; }
                            input {
                                submitKey: SubmitKey.Search
                                onSubmitted: { searchPage.go(); }
                            }
                        }
                        Label {
                            id: searchNote
                            text: ""
                            visible: text !== ""
                            multiline: true
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: Color.create("#888888")
                        }
                        ActivityIndicator {
                            visible: searchPage.busy
                            running: searchPage.busy
                            preferredWidth: 80; preferredHeight: 80
                            horizontalAlignment: HorizontalAlignment.Center
                        }
                        Button {
                            visible: searchPage.more && !searchPage.busy
                            text: qsTr("Search older messages")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: { searchPage.extend(); }
                        }
                    }
                    ListView {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        dataModel: ArrayDataModel { id: searchModel }
                        property variant emojiBase: rootPane.emojiStyle
                        property string pressed: rootPane.accentTint("33")
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: foundItem
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(foundItem.ListItem.view.pressed) : Color.Transparent
                                    Container {
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        topPadding: 14; bottomPadding: 14; leftPadding: 20; rightPadding: 20
                                        Container {
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                            bottomMargin: 0
                                            Label {
                                                text: ListItemData.name
                                                textFormat: TextFormat.Plain
                                                textStyle.fontSize: FontSize.Small
                                                textStyle.fontWeight: FontWeight.Bold
                                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            }
                                            Label {
                                                text: ListItemData.time
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: Color.create("#888888")
                                            }
                                        }
                                        Label {
                                            text: ListItemData.text
                                            textFormat: TextFormat.Plain
                                            multiline: true
                                            autoSize.maxLineCount: 3
                                            textStyle.base: foundItem.ListItem.view.emojiBase
                                            topMargin: 0
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        onTriggered: {
                            var eventId = searchModel.data(indexPath).eventId;
                            searchSheet.close();
                            detailsSheet.close();
                            if (rootPane.openChat) rootPane.openChat.jumpTo(eventId);
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: quickSlotDef
            Container {
                property int place: 0
                property string key: ""
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                background: quickPage.slot === place ? Color.create(rootPane.accentTint("55")) : Color.Transparent
                topPadding: 14; bottomPadding: 14
                Label {
                    text: key
                    textFormat: TextFormat.Plain
                    textStyle.base: rootPane.emojiStyle
                    textStyle.fontSize: FontSize.XLarge
                    horizontalAlignment: HorizontalAlignment.Center
                }
                gestureHandlers: [
                    TapHandler { onTapped: { quickPage.slot = place; } }
                ]
            }
        },
        // The emoji that are offered first for reactions
        Sheet {
            id: quickSheet
            content: Page {
                id: quickPage
                property int slot: 0            // the one that is being changed
                property bool onlyOne: false    // it closes after one change

                function show(at, one) {
                    slot = at;
                    onlyOne = one;
                    fill();
                    quickGrid.start();
                    quickSheet.open();
                }

                function fill() {
                    var keys = matrixApi.quickReactions;
                    while (quickSlots.count() < keys.length) {
                        var added = quickSlotDef.createObject();
                        added.place = quickSlots.count();
                        quickSlots.add(added);
                    }
                    for (var i = 0; i < keys.length; i++) quickSlots.at(i).key = keys[i];
                }

                titleBar: TitleBar {
                    title: qsTr("Quick Reactions")
                    dismissAction: ActionItem {
                        title: qsTr("Done")
                        onTriggered: { quickSheet.close(); }
                    }
                    acceptAction: ActionItem {
                        title: qsTr("Reset")
                        onTriggered: { matrixApi.resetQuickReactions(); }
                    }
                }
                Container {
                    Label {
                        text: qsTr("Tap a place, then the emoji for it.")
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: Color.create("#888888")
                    }
                    Container {
                        id: quickSlots
                        horizontalAlignment: HorizontalAlignment.Fill
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        leftPadding: 20; rightPadding: 20
                    }
                    EmojiGrid {
                        id: quickGrid
                        emojiBase: rootPane.emojiStyle
                        font: chatBackground.emojiFont
                        pressed: rootPane.accentTint("33")
                        onPicked: {
                            matrixApi.setQuickReaction(quickPage.slot, key);
                            if (quickPage.onlyOne) quickSheet.close();
                        }
                    }
                }
                onCreationCompleted: {
                    matrixApi.quickReactionsChanged.connect(function() { quickPage.fill(); });
                }
            }
        },
        Sheet {
            id: profileSheet
            onOpened: { ownLook.load(""); }
            onClosed: { ownLook.stop(); }
            content: Page {
                titleBar: TitleBar {
                    title: qsTr("Your Profile")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { profileSheet.close(); }
                    }
                }
                ScrollView {
                    scrollViewProperties.scrollMode: ScrollMode.Vertical
                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: 30; bottomPadding: 40; leftPadding: 30; rightPadding: 30
                        LookEditor {
                            id: ownLook
                            note: qsTr("This is how others see you, and anyone can see it. Changing it can also replace the looks you chose for single rooms. For those, open the details of a chat.")
                        }
                    }
                }
            }
        },
        Sheet {
            id: pinsSheet
            onClosed: { pinsPage.roomId = ""; }
            content: Page {
                id: pinsPage
                property string roomId: ""

                function show(room) {
                    roomId = room;
                    refresh(room);
                    pinsSheet.open();
                }

                function refresh(room) {
                    if (roomId === "" || room !== roomId) return;
                    var pins = matrixApi.pinnedMessages(roomId);
                    pinsModel.clear();
                    for (var i = 0; i < pins.length; i++) {
                        pinsModel.append({
                            eventId: pins[i].eventId,
                            name: pins[i].name,
                            time: pins[i].timestamp > 0 ? rootPane.listTime(pins[i].timestamp) : "",
                            text: pins[i].text
                        });
                    }
                    pinsNote.visible = pins.length === 0;
                }

                titleBar: TitleBar {
                    title: qsTr("Pinned Messages")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { pinsSheet.close(); }
                    }
                }
                Container {
                    Label {
                        id: pinsNote
                        visible: false
                        text: qsTr("Nothing is pinned here any more.")
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.color: Color.create("#888888")
                    }
                    ListView {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        dataModel: ArrayDataModel { id: pinsModel }
                        property variant emojiBase: rootPane.emojiStyle
                        property string pressed: rootPane.accentTint("33")

                        function unpin(eventId) {
                            matrixApi.setPinned(pinsPage.roomId, eventId, false);
                        }

                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: pinItem
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(pinItem.ListItem.view.pressed) : Color.Transparent
                                    contextActions: [
                                        ActionSet {
                                            title: qsTr("Pinned message")
                                            ActionItem {
                                                title: qsTr("Unpin")
                                                onTriggered: { pinItem.ListItem.view.unpin(ListItemData.eventId); }
                                            }
                                        }
                                    ]
                                    Container {
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        topPadding: 14; bottomPadding: 14; leftPadding: 20; rightPadding: 20
                                        Container {
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                            bottomMargin: 0
                                            Label {
                                                text: ListItemData.name
                                                textFormat: TextFormat.Plain
                                                textStyle.fontSize: FontSize.Small
                                                textStyle.fontWeight: FontWeight.Bold
                                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            }
                                            Label {
                                                text: ListItemData.time
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: Color.create("#888888")
                                            }
                                        }
                                        Label {
                                            text: ListItemData.text
                                            textFormat: TextFormat.Plain
                                            multiline: true
                                            autoSize.maxLineCount: 3
                                            textStyle.base: pinItem.ListItem.view.emojiBase
                                            topMargin: 0
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        onTriggered: {
                            var eventId = pinsModel.data(indexPath).eventId;
                            pinsSheet.close();
                            if (rootPane.openChat) rootPane.openChat.jumpTo(eventId);
                        }
                    }
                }
            }
        },
        Sheet {
            id: membersSheet
            content: Page {
                titleBar: TitleBar {
                    title: qsTr("Members")
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { membersSheet.close(); }
                    }
                }
                Container {
                    ListView {
                        dataModel: ArrayDataModel { id: memberModel }
                        property variant emojiBase: rootPane.emojiStyle
                        property string pressed: rootPane.accentTint("33")
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: memberItem
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(memberItem.ListItem.view.pressed) : Color.Transparent
                                    Container {
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        topPadding: 14; bottomPadding: 14; leftPadding: 20; rightPadding: 20
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        Container {
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            Label {
                                                text: ListItemData.own ? qsTr("%1 (you)").arg(ListItemData.name) : ListItemData.name
                                                textFormat: TextFormat.Plain
                                                textStyle.base: memberItem.ListItem.view.emojiBase
                                                bottomMargin: 0
                                            }
                                            // Names can be made up, the address can't
                                            Label {
                                                text: ListItemData.userId
                                                textFormat: TextFormat.Plain
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: Color.create("#888888")
                                                topMargin: 0
                                            }
                                        }
                                        Label {
                                            text: ListItemData.invited ? qsTr("Invited") : ListItemData.role
                                            textStyle.fontSize: FontSize.XSmall
                                            textStyle.color: Color.create("#888888")
                                            verticalAlignment: VerticalAlignment.Center
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        onTriggered: {
                            var member = memberModel.data(indexPath);
                            if (member.own) return;
                            personPage.show(detailsPage.roomId, member.userId, member.name);
                        }
                    }
                }
            }
        },
        // Who has read one of our messages
        Sheet {
            id: readersSheet
            onClosed: {
                readersPage.roomId = "";
                readersModel.clear();
            }
            content: Page {
                id: readersPage
                property string roomId: ""
                property string eventId: ""
                property int count: 0
                property int most: 100      // each one takes time to look up
                property string shown: ""

                function show(room, id) {
                    roomId = room;
                    eventId = id;
                    shown = "";
                    readersModel.clear();
                    refresh(room);
                    readersSheet.open();
                }

                function refresh(room) {
                    if (roomId === "" || room !== roomId) return;
                    var all = matrixApi.readers(roomId, eventId);
                    count = all.length;
                    var userIds = all.slice(0, most);
                    if (userIds.join(" ") === shown) return;
                    shown = userIds.join(" ");
                    readersModel.clear();
                    for (var i = 0; i < userIds.length; i++) readersModel.append(rowFor(userIds[i]));
                }

                function rowFor(userId) {
                    var url = matrixApi.memberAvatar(roomId, userId);
                    return {
                        userId: userId,
                        name: matrixApi.memberName(roomId, userId),
                        faceUrl: url,
                        face: (url !== "" ? matrixApi.roundFace(url) : "") || "asset:///images/face.png"
                    };
                }

                // Their name or picture arrived
                function showPerson(userId, faceUrl) {
                    for (var i = 0; i < readersModel.size(); i++) {
                        var row = readersModel.value(i);
                        if (userId !== "" ? row.userId === userId : row.faceUrl === faceUrl)
                            readersModel.replace(i, rowFor(row.userId));
                    }
                }

                titleBar: TitleBar {
                    title: qsTr("Seen by %1").arg(readersPage.count)
                    dismissAction: ActionItem {
                        title: qsTr("Close")
                        onTriggered: { readersSheet.close(); }
                    }
                }
                Container {
                    Label {
                        visible: readersPage.count > readersPage.most
                        text: qsTr("The latest %1:").arg(readersPage.most)
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: Color.create("#888888")
                    }
                    ListView {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        dataModel: ArrayDataModel { id: readersModel }
                        property variant emojiBase: rootPane.emojiStyle
                        property string pressed: rootPane.accentTint("33")
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: readerItem
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(readerItem.ListItem.view.pressed) : Color.Transparent
                                    Container {
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        topPadding: 12; bottomPadding: 12; leftPadding: 20; rightPadding: 20
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        ImageView {
                                            imageSource: ListItemData.face
                                            preferredWidth: 72; preferredHeight: 72
                                            scalingMethod: ScalingMethod.AspectFit
                                            verticalAlignment: VerticalAlignment.Center
                                        }
                                        Container {
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            verticalAlignment: VerticalAlignment.Center
                                            leftMargin: 20
                                            Label {
                                                text: ListItemData.name
                                                textFormat: TextFormat.Plain
                                                textStyle.base: readerItem.ListItem.view.emojiBase
                                                bottomMargin: 0
                                            }
                                            Label {
                                                text: ListItemData.userId
                                                textFormat: TextFormat.Plain
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: Color.create("#888888")
                                                topMargin: 0
                                            }
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        onTriggered: {
                            var reader = readersModel.data(indexPath);
                            personPage.show(readersPage.roomId, reader.userId, reader.name);
                        }
                    }
                }
            }
        },
        SystemDialog {
            id: leaveDialog
            property string roomId: ""
            title: qsTr("Leave Chat")
            confirmButton.label: qsTr("Leave")
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (leaveDialog.result === SystemUiResult.ConfirmButtonSelection) {
                    matrixApi.leaveRoom(leaveDialog.roomId);
                }
            }
        },
        SystemDialog {
            id: deleteDialog
            property string roomId: ""
            property string eventId: ""
            title: qsTr("Delete Message")
            body: qsTr("Delete this message for everyone in the chat?")
            confirmButton.label: qsTr("Delete")
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (deleteDialog.result === SystemUiResult.ConfirmButtonSelection) {
                    matrixApi.deleteMessage(deleteDialog.roomId, deleteDialog.eventId);
                }
            }
        },
        SystemDialog {
            id: encryptionDialog
            title: qsTr("Encrypted Chat")
            body: qsTr("Messages in this chat are end-to-end encrypted. Only the devices of the people in it can read them.\n\nMessages: Megolm (m.megolm.v1.aes-sha2), which uses AES-256 and HMAC-SHA-256, signed with Ed25519.\n\nSharing the keys: Olm, a Double Ratchet with Curve25519.\n\nThe server can still see who is in the chat and when messages are sent.")
            confirmButton.label: qsTr("OK")
        },
        // One tap could otherwise disturb many people
        SystemDialog {
            id: groupCallDialog
            title: qsTr("Start a call?")
            body: qsTr("Everyone in this chat sees it and can join.")
            confirmButton.label: qsTr("Start")
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (groupCallDialog.result === SystemUiResult.ConfirmButtonSelection && openChat)
                    call.beginShared(openChat.roomId);
            }
        },
        SystemDialog {
            id: keyNoteDialog
            property string roomId: ""
            property string kind: ""
            confirmButton.label: qsTr("Got it")
            cancelButton.label: qsTr("Remind me")
            onFinished: {
                if (keyNoteDialog.result === SystemUiResult.ConfirmButtonSelection)
                    matrixApi.dismissKeyNote(keyNoteDialog.roomId, keyNoteDialog.kind);
            }
        },
        SystemDialog {
            id: leftOutDialog
            title: qsTr("Unverified Device")
            confirmButton.label: qsTr("OK")
        },
        SystemDialog {
            id: secureConnectionDialog
            title: qsTr("Secure Connection Failed")
            confirmButton.label: qsTr("OK")
        },
        SystemDialog {
            id: verifyResultDialog
            title: qsTr("Device Verification")
            confirmButton.label: qsTr("OK")
        },
        SystemDialog {
            id: backupResultDialog
            title: qsTr("Key Backup")
            confirmButton.label: qsTr("OK")
        },
        FilePicker {
            id: keyPicker
            type: FileType.Other
            title: qsTr("Select Backup File .txt")
            onFileSelected: {
                if (rootPane.activeFileRequester) {
                    rootPane.activeFileRequester.selectedPath = selectedFiles[0];
                }
            }
        },
        FilePicker {
            id: anyFilePicker
            type: FileType.Document | FileType.Picture | FileType.Music | FileType.Video | FileType.Other
            defaultType: FileType.Document
            filter: ["*"]
            title: qsTr("Choose a File")
            onFileSelected: {
                if (rootPane.openChat) rootPane.openChat.holdFile(selectedFiles[0], "m.file");
            }
        },
        FilePicker {
            id: videoPicker
            type: FileType.Video
            title: qsTr("Choose a Video")
            onFileSelected: {
                if (rootPane.openChat) rootPane.openChat.holdFile(selectedFiles[0], "m.video");
            }
        },
        FilePicker {
            id: imagePicker
            type: FileType.Picture
            mode: FilePickerMode.PickerMultiple
            title: qsTr("Select Photos")
            onFileSelected: {
                if (rootPane.openChat) rootPane.openChat.holdPhotos(selectedFiles);
            }
        },
        ComponentDefinition {
            id: roomListPageDef
            Page {
                id: roomListPage
                attachedObjects: [
                    ComponentDefinition {
                        id: spaceOptionDef
                        Option {}
                    },
                    ActionItem {
                        id: browseSpaceAction
                        title: qsTr("Browse Rooms")
                        imageSource: rootPane.art + "tab_rooms.png"
                        onTriggered: { browsePage.show(rootPane.spaceId); }
                    },
                    ActionItem {
                        id: leaveSpaceAction
                        title: qsTr("Leave Space")
                        onTriggered: {
                            leaveDialog.roomId = rootPane.spaceId;
                            leaveDialog.title = qsTr("Leave Space");
                            leaveDialog.body = qsTr("Leave %1? You stay in its rooms, but may need a new invite to come back to the space.").arg(matrixApi.roomInfo(rootPane.spaceId).displayName);
                            leaveDialog.show();
                        }
                    }
                ]

                property string spacesShown: ""
                property bool fillingSpaces: false
                property bool spaceActions: false

                function unreadText(count) {
                    return count === 0 ? "" : count === 1 ? qsTr("%1 unread chat").arg(count) : qsTr("%1 unread chats").arg(count);
                }

                // Only for the Rooms tab
                function fillSpaces(spaces) {
                    var shown = "";
                    for (var i = 0; i < spaces.length; i++)
                        shown += spaces[i].roomId + "\n" + spaces[i].displayName + "\n";
                    fillingSpaces = true;
                    // Not every time, as it may be open
                    if (shown !== spacesShown || spacePicker.count() === 0) {
                        spacePicker.removeAll();
                        var all = spaceOptionDef.createObject();
                        all.text = qsTr("All rooms");
                        all.value = "";
                        spacePicker.add(all);
                        for (i = 0; i < spaces.length; i++) {
                            var option = spaceOptionDef.createObject();
                            option.text = spaces[i].displayName;
                            option.value = spaces[i].roomId;
                            spacePicker.add(option);
                        }
                        spacesShown = shown;
                    }
                    var index = 0;
                    for (i = 0; i < spaces.length; i++) {
                        spacePicker.at(i + 1).description = unreadText(spaces[i].unread);
                        if (spaces[i].roomId === rootPane.spaceId) index = i + 1;
                    }
                    spacePicker.selectedIndex = index;
                    fillingSpaces = false;
                    spacePicker.visible = spaces.length > 0;

                    var inSpace = index > 0;
                    if (inSpace && !spaceActions) {
                        roomListPage.addAction(browseSpaceAction, ActionBarPlacement.OnBar);
                        roomListPage.addAction(leaveSpaceAction, ActionBarPlacement.InOverflow);
                    } else if (!inSpace && spaceActions) {
                        roomListPage.removeAction(browseSpaceAction);
                        roomListPage.removeAction(leaveSpaceAction);
                    }
                    spaceActions = inSpace;
                }

                property variant rooms: []
                property variant nav: null
                property variant invites: []
                property string heading: ""
                property string emptyText: ""
                property bool people: false

                actions: [
                    ActionItem {
                        title: roomListPage.people ? qsTr("New DM") : qsTr("Join Room")
                        imageSource: "asset:///images/ic_add.png"
                        ActionBar.placement: ActionBarPlacement.OnBar
                        onTriggered: { newChatPage.show(roomListPage.people); }
                    },
                    ActionItem {
                        title: qsTr("New Room")
                        imageSource: "asset:///images/ic_add.png"
                        ActionBar.placement: ActionBarPlacement.InOverflow
                        onTriggered: { newRoomPage.show(); }
                    }
                ]

                function rowFor(room) {
                    var url = room.avatarUrl || "";
                    // loadRooms() has these, roomInfo() and the first sync don't
                    var known = room.unread !== undefined;
                    var unread = known ? room.unread : matrixApi.unreadCount(room.roomId);
                    var marked = unread === 0 && (known ? room.marked : matrixApi.markedUnread(room.roomId));
                    return {
                        roomId: room.roomId,
                        displayName: room.displayName,
                        avatarUrl: url,
                        avatarPath: avatarPathFor(url),
                        lastTime: room.lastTime || 0,
                        timeText: rootPane.listTime(room.lastTime || 0),
                        previewText: rootPane.previewText(room),
                        presence: matrixApi.presenceState(room.roomId),
                        tag: known ? room.tag : matrixApi.roomTag(room.roomId),
                        muted: known ? room.muted : isMuted(room.roomId),
                        isDraft: room.draft ? true : false,
                        mark: markFor(room),
                        unread: marked ? 1 : unread,
                        badge: marked ? "\u2022" : unread > 99 ? qsTr("99+") : "" + unread
                    };
                }

                function isMuted(roomId) {
                    return matrixApi.mutedUntil(roomId) > 0 || matrixApi.notificationMode(roomId) === "none";
                }

                // Without a roomId, all of them
                function showMuted(roomId) {
                    for (var i = 0; i < roomModel.size(); i++) {
                        var item = roomModel.value(i);
                        if (roomId !== "" && item.roomId !== roomId) continue;
                        var muted = isMuted(item.roomId);
                        if (item.muted === muted) continue;
                        item.muted = muted;
                        roomModel.replace(i, item);
                    }
                }

                // Favourites first, those with low priority last, and the newest first in each
                function goesBefore(a, b) {
                    var rank = { favourite: 0, low: 2 };
                    var first = a.tag === "" ? 1 : rank[a.tag], second = b.tag === "" ? 1 : rank[b.tag];
                    return first !== second ? first < second : a.lastTime > b.lastTime;
                }

                // In front of the last message: how far ours got, or a dot
                function markFor(room) {
                    if (room.draft || room.lastSender !== matrixApi.userId) return "dot";
                    return room.lastRead ? "read" : "sent";
                }

                // Local file for a picture. Empty while it downloads;
                // matrixApiMediaDownloaded follows when it is ready.
                function avatarPathFor(url) {
                    return url.indexOf("mxc://") === 0 ? matrixApi.localMediaUrl(url) : "";
                }
                
                // Our own picture and address, above the list
                property string ownFaceUrl: ""
                property string ownFacePath: ""

                function showOwnFace() {
                    var all = rooms; // see onRoomsChanged
                    ownFaceUrl = matrixApi.ownAvatar(all.length > 0 ? all[0].roomId : "");
                    ownFacePath = ownFaceUrl !== "" ? matrixApi.localMediaUrl(ownFaceUrl) : "";
                }

                titleBar: TitleBar {
                    kind: TitleBarKind.FreeForm
                    scrollBehavior: TitleBarScrollBehavior.Sticky
                    kindProperties: FreeFormTitleBarKindProperties {
                        Container {
                            layout: DockLayout {}
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill
                            ImageView {
                                imageSource: rootPane.art + "header.png"
                                scalingMethod: ScalingMethod.Fill
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                            }
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                ImageView {
                                    imageSource: roomListPage.ownFacePath !== "" ? roomListPage.ownFacePath
                                                                                 : "asset:///images/default_avatar.png"
                                    preferredWidth: 112
                                    scalingMethod: ScalingMethod.AspectFill
                                    verticalAlignment: VerticalAlignment.Fill
                                    gestureHandlers: [
                                        TapHandler { onTapped: { profileSheet.open(); } }
                                    ]
                                }
                                Container {
                                    leftMargin: 20
                                    verticalAlignment: VerticalAlignment.Center
                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                    Label {
                                        text: roomListPage.heading
                                        textStyle.color: Color.White
                                        textStyle.fontSize: FontSize.Large
                                        bottomMargin: 0
                                    }
                                    Label {
                                        text: matrixApi.userId
                                        textFormat: TextFormat.Plain
                                        textStyle.color: Color.White
                                        textStyle.fontSize: FontSize.XSmall
                                        topMargin: 0
                                    }
                                }
                            }
                        }
                    }
                }

                Container {
                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    DropDown {
                        id: spacePicker
                        visible: false
                        title: qsTr("Space")
                        horizontalAlignment: HorizontalAlignment.Fill
                        onSelectedIndexChanged: {
                            if (roomListPage.fillingSpaces || selectedIndex < 0) return;
                            var id = at(selectedIndex).value;
                            if (id !== rootPane.spaceId) rootPane.chooseSpace(id);
                        }
                        onExpandedChanged: {
                            if (expanded) roomListPage.fillSpaces(matrixApi.loadSpaces());
                        }
                    }
                    // Invites, at most three so that the list keeps its space
                    Container {
                        id: inviteList
                        horizontalAlignment: HorizontalAlignment.Fill
                    }
                    Label {
                        visible: roomListPage.invites.length > 3
                        text: qsTr("and %1 more invites").arg(roomListPage.invites.length - 3)
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: Color.create("#888888")
                        horizontalAlignment: HorizontalAlignment.Center
                    }
                    Container {
                        visible: roomListPage.rooms.length === 0 && roomListPage.invites.length === 0 && !matrixApi.loading
                        horizontalAlignment: HorizontalAlignment.Fill
                        topPadding: rootPane.compact ? 80 : 240
                        leftPadding: 40; rightPadding: 40
                        ImageView {
                            imageSource: rootPane.art + (roomListPage.people ? "tab_dms.png" : "tab_rooms.png")
                            preferredWidth: 128; preferredHeight: 128
                            horizontalAlignment: HorizontalAlignment.Center
                        }
                        Label {
                            text: roomListPage.emptyText
                            multiline: true
                            textStyle.fontSize: FontSize.Large
                            textStyle.textAlign: TextAlign.Center
                            horizontalAlignment: HorizontalAlignment.Center
                        }
                    }
                    ListView {
                        id: roomListView
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        dataModel: ArrayDataModel { id: roomModel }

                        // List items reach this through ListItem.view, as they
                        // can't see anything else on the page
                        function setTag(roomId, tag) {
                            matrixApi.setRoomTag(roomId, tag);
                        }

                        function mute(roomId, name) {
                            muteDialog.ask(roomId, name);
                        }

                        function setUnread(roomId, unread) {
                            matrixApi.setUnread(roomId, unread);
                        }

                        function confirmLeave(roomId, name) {
                            leaveDialog.roomId = roomId;
                            leaveDialog.title = qsTr("Leave Chat");
                            leaveDialog.body = qsTr("Leave %1? Its messages will be removed from this phone, and you may need a new invite to come back.").arg(name);
                            leaveDialog.show();
                        }
                        
                        property variant emojiBase: rootPane.emojiStyle
                        property string accent: rootPane.accent
                        property string pressed: rootPane.accentTint("33")
                        property int faceSize: rootPane.compact ? 104 : 128
                        listItemComponents: [
                            ListItemComponent {
                                // ArrayDataModel gives every item the type "". With any other
                                // type here, Cascades shows its own plain rows instead.
                                type: ""
                                Container {
                                    id: roomItemRoot
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: ListItem.active ? Color.create(roomItemRoot.ListItem.view.pressed) : Color.Transparent

                                    contextActions: [
                                        ActionSet {
                                            title: ListItemData.displayName
                                            ActionItem {
                                                title: ListItemData.unread > 0 ? qsTr("Mark as Read") : qsTr("Mark as Unread")
                                                onTriggered: {
                                                    roomItemRoot.ListItem.view.setUnread(ListItemData.roomId, !(ListItemData.unread > 0));
                                                }
                                            }
                                            ActionItem {
                                                title: qsTr("Mute for a While")
                                                onTriggered: { roomItemRoot.ListItem.view.mute(ListItemData.roomId, ListItemData.displayName); }
                                            }
                                            ActionItem {
                                                title: ListItemData.tag === "favourite" ? qsTr("Remove from Favourites") : qsTr("Add to Favourites")
                                                onTriggered: {
                                                    roomItemRoot.ListItem.view.setTag(ListItemData.roomId, ListItemData.tag === "favourite" ? "" : "favourite");
                                                }
                                            }
                                            ActionItem {
                                                title: ListItemData.tag === "low" ? qsTr("Normal Priority") : qsTr("Low Priority")
                                                onTriggered: {
                                                    roomItemRoot.ListItem.view.setTag(ListItemData.roomId, ListItemData.tag === "low" ? "" : "low");
                                                }
                                            }
                                            DeleteActionItem {
                                                title: qsTr("Leave")
                                                onTriggered: {
                                                    roomItemRoot.ListItem.view.confirmLeave(ListItemData.roomId, ListItemData.displayName);
                                                }
                                            }
                                        }
                                    ]

                                    Container {
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        rightPadding: 20

                                        // The pictures touch the edge and each other
                                        ImageView {
                                            preferredWidth: roomItemRoot.ListItem.view.faceSize
                                            preferredHeight: roomItemRoot.ListItem.view.faceSize
                                            scalingMethod: ScalingMethod.AspectFill
                                            imageSource: ListItemData.avatarPath ? ListItemData.avatarPath
                                                                                 : "asset:///images/default_avatar.png"
                                            verticalAlignment: VerticalAlignment.Center
                                        }
                                        Container {
                                            leftMargin: 24
                                            verticalAlignment: VerticalAlignment.Center
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            Container {
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                                // Online or away, in a direct chat
                                                ImageView {
                                                    visible: ListItemData.presence !== ""
                                                    imageSource: "asset:///images/" + (ListItemData.presence === "online" ? "online" : "away") + ".png"
                                                    preferredWidth: 22; preferredHeight: 22
                                                    rightMargin: 10
                                                    verticalAlignment: VerticalAlignment.Center
                                                }
                                                Label {
                                                    text: ListItemData.displayName
                                                    textFormat: TextFormat.Plain
                                                    textStyle.fontSize: FontSize.Medium
                                                    textStyle.fontWeight: ListItemData.unread > 0 ? FontWeight.Bold : FontWeight.Normal
                                                    verticalAlignment: VerticalAlignment.Center
                                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                                }
                                                Label {
                                                    visible: ListItemData.muted
                                                    text: "\uD83D\uDD15"
                                                    textStyle.base: roomItemRoot.ListItem.view.emojiBase
                                                    textStyle.fontSize: FontSize.XSmall
                                                    verticalAlignment: VerticalAlignment.Center
                                                    rightMargin: 10
                                                }
                                                // A star, or an arrow down for low priority
                                                Label {
                                                    visible: ListItemData.tag !== ""
                                                    text: ListItemData.tag === "favourite" ? "\u2605" : "\u2193"
                                                    textStyle.fontSize: FontSize.Small
                                                    textStyle.color: ListItemData.tag === "favourite" ? Color.create("#F0A020") : Color.create("#888888")
                                                    verticalAlignment: VerticalAlignment.Center
                                                    rightMargin: 10
                                                }
                                                Label {
                                                    text: ListItemData.timeText
                                                    textStyle.fontSize: FontSize.XSmall
                                                    textStyle.color: ListItemData.unread > 0 ? Color.create(roomItemRoot.ListItem.view.accent) : Color.create("#888888")
                                                    verticalAlignment: VerticalAlignment.Center
                                                }
                                            }
                                            Container {
                                                visible: ListItemData.previewText !== ""
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                                topMargin: 4
                                                ImageView {
                                                    imageSource: "asset:///images/" + ListItemData.mark + ".png"
                                                    preferredWidth: 28; preferredHeight: 28
                                                    rightMargin: 10
                                                    verticalAlignment: VerticalAlignment.Center
                                                }
                                                Label {
                                                    text: ListItemData.previewText
                                                    textFormat: TextFormat.Plain
                                                    textStyle.base: roomItemRoot.ListItem.view.emojiBase
                                                    textStyle.fontSize: FontSize.Small
                                                    textStyle.color: ListItemData.isDraft ? Color.create(roomItemRoot.ListItem.view.accent) : Color.create("#888888")
                                                    verticalAlignment: VerticalAlignment.Center
                                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                                }
                                                Container {
                                                    visible: ListItemData.unread > 0
                                                    layout: DockLayout {}
                                                    // The size of the picture. In less, its lower edge is cut off.
                                                    preferredHeight: 44; minHeight: 44
                                                    minWidth: 44
                                                    leftMargin: 12
                                                    verticalAlignment: VerticalAlignment.Center
                                                    ImageView {
                                                        imageSource: "asset:///images/badge.amd"
                                                        horizontalAlignment: HorizontalAlignment.Fill
                                                        verticalAlignment: VerticalAlignment.Fill
                                                    }
                                                    Container {
                                                        leftPadding: 14; rightPadding: 14
                                                        horizontalAlignment: HorizontalAlignment.Center
                                                        verticalAlignment: VerticalAlignment.Center
                                                        Label {
                                                            text: ListItemData.badge
                                                            textStyle.fontSize: FontSize.XSmall
                                                            textStyle.fontWeight: FontWeight.Bold
                                                            textStyle.color: Color.White
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    Divider { topMargin: 0; bottomMargin: 0 }
                                }
                            }
                        ]
                        
                        onTriggered: {
                            rootPane.openRoom(roomListPage.nav, dataModel.data(indexPath));
                        }
                    }
                    Container {
                        visible: matrixApi.loading
                        horizontalAlignment: HorizontalAlignment.Center
                        ActivityIndicator {
                            running: matrixApi.loading
                            preferredWidth: 80
                            preferredHeight: 80
                        }
                    }
                }
                onInvitesChanged: {
                    inviteList.removeAll();
                    for (var i = 0; i < invites.length && i < 3; i++) {
                        var row = inviteDef.createObject();
                        row.roomId = invites[i].roomId;
                        row.name = invites[i].name;
                        // Names can be made up, the address can't
                        row.detail = (invites[i].space ? qsTr("Invited to this space by %1") : qsTr("Invited by %1")).arg(invites[i].inviter);
                        inviteList.add(row);
                    }
                }
                onRoomsChanged: {
                    var started = Date.now();
                    roomModel.clear();
                    // Only read once: each use of the property converts the whole list again
                    var all = rooms;
                    // The newest are first already
                    var rows = { favourite: [], usual: [], low: [] };
                    for (var i = 0; i < all.length; i++) {
                        var row = rowFor(all[i]);
                        rows[row.tag === "" ? "usual" : row.tag].push(row);
                    }
                    var sorted = rows.favourite.concat(rows.usual, rows.low);
                    var read = Date.now();
                    for (var j = 0; j < sorted.length; j++) roomModel.append(sorted[j]);
                    matrixApi.addToLog("Timing: " + sorted.length + " rows read in " + (read - started) + " ms, added in " +
                                       (Date.now() - read) + " ms");
                    showOwnFace();
                }
                onCreationCompleted: {
                    matrixApi.roomPreviewChanged.connect(function(roomId) {
                        for (var i = 0; i < roomModel.size(); i++) {
                            if (roomModel.value(i).roomId !== roomId) continue;
                            var row = rowFor(matrixApi.roomInfo(roomId));
                            roomModel.removeAt(i);
                            var j = 0;
                            while (j < roomModel.size() && goesBefore(roomModel.value(j), row)) j++;
                            roomModel.insert(j, row);
                            break;
                        }
                    });
                    // It stays where it is
                    matrixApi.draftChanged.connect(function(roomId) {
                        for (var i = 0; i < roomModel.size(); i++) {
                            if (roomModel.value(i).roomId !== roomId) continue;
                            roomModel.replace(i, rowFor(matrixApi.roomInfo(roomId)));
                            break;
                        }
                    });

                    matrixApi.ownProfileChanged.connect(function() { showOwnFace(); });
                    matrixApi.memberNameChanged.connect(function(roomId, userId) {
                        if (userId === matrixApi.userId) showOwnFace();
                        for (var i = 0; i < roomModel.size(); i++) {
                            var item = roomModel.value(i);
                            if (item.roomId !== roomId) continue;
                            var room = matrixApi.roomInfo(roomId);
                            if (room.lastSender === userId) {
                                item.previewText = rootPane.previewText(room);
                                roomModel.replace(i, item);
                            }
                            break;
                        }
                    });

                    matrixApi.receiptReceived.connect(function(roomId, eventId, userId) {
                        if (userId === matrixApi.userId) return;
                        for (var i = 0; i < roomModel.size(); i++) {
                            var item = roomModel.value(i);
                            if (item.roomId !== roomId) continue;
                            if (item.mark === "sent" && markFor(matrixApi.roomInfo(roomId)) === "read") {
                                item.mark = "read";
                                roomModel.replace(i, item);
                            }
                            break;
                        }
                    });

                    matrixApi.presenceChanged.connect(function(roomId) {
                        for (var i = 0; i < roomModel.size(); i++) {
                            var item = roomModel.value(i);
                            if (roomId !== "" && item.roomId !== roomId) continue;
                            var presence = matrixApi.presenceState(item.roomId);
                            if (item.presence === presence) continue;
                            item.presence = presence;
                            roomModel.replace(i, item);
                        }
                        // This comes now and then, so look if the time of one is over
                        if (roomId === "") showMuted("");
                    });
                    matrixApi.notificationsChanged.connect(function(roomId) { showMuted(roomId); });

                    matrixApi.roomRead.connect(function(roomId) {
                        for (var i = 0; i < roomModel.size(); i++) {
                            var item = roomModel.value(i);
                            if (item.roomId !== roomId) continue;
                            if (item.unread > 0) {
                                item.unread = 0;
                                roomModel.replace(i, item);
                            }
                            break;
                        }
                    });

                    matrixApi.roomNameUpdated.connect(function(roomId, name) {
                        for (var i = 0; i < roomModel.size(); i++) {
                            var item = roomModel.value(i);
                            if (item.roomId === roomId) {
                                item.displayName = name;
                                roomModel.replace(i, item);
                                break;
                            }
                        }
                    });
                    
                    matrixApi.avatarUpdated.connect(function(roomId, avatarUrl) {
                        for (var i = 0; i < roomModel.size(); i++) {
                            var item = roomModel.value(i);
                            if (item.roomId === roomId) {
                                item.avatarUrl = avatarUrl;
                                item.avatarPath = avatarPathFor(avatarUrl);
                                roomModel.replace(i, item);
                                break;
                            }
                        }
                    });
                    
                    rootPane.matrixApiMediaDownloaded.connect(function(mxc, localPath) {
                        if (ownFaceUrl !== "" && mxc === ownFaceUrl) ownFacePath = localPath;
                        for (var i = 0; i < roomModel.size(); i++) {
                            var item = roomModel.value(i);
                            if (item.avatarUrl === mxc) {
                                item.avatarPath = localPath;
                                roomModel.replace(i, item);
                            }
                        }
                    });
                }
            }
        },
        ComponentDefinition {
            id: chatPageDef
            Page {
                id: chatPage
                objectName: "chatPageInstance"
                property variant nav: null
                property string roomId: ""
                property string roomName: ""
                property string avatarUrl: ""
                property string avatarPath: ""
                onAvatarUrlChanged: {
                    avatarPath = avatarUrl.indexOf("mxc://") === 0 ? matrixApi.localMediaUrl(avatarUrl) : "";
                }
                property bool shouldPopulate: false
                property bool isPopulated: false
                property string draft: ""
                property bool recording: false
                // This page is waiting for its recording to be finished
                property bool voicePending: false

                property bool dark: rootPane.dark
                property variant pageColor: dark ? Color.create("#15191E") : Color.create("#E9EDF1")
                property variant barColor: dark ? Color.create("#1E242B") : Color.create("#F7F9FA")
                property variant textColor: dark ? Color.create("#F1F3F5") : Color.create("#17191C")
                property variant metaColor: dark ? Color.create("#A3ADB8") : Color.create(nativeStyle ? "#56606A" : "#66707B") // darker, for the grey background
                // The message box is dark in both themes
                property variant inputColor: Color.create("#353535")

                property real paneWidth: 720
                property variant ownMetaColor: Color.create(dark ? chatBackground.metaDark : chatBackground.metaLight)

                property bool nativeStyle: rootPane.nativeStyle
                onNativeStyleChanged: {
                    if (!isPopulated) return;
                    // The rest follows by itself, but reactions and readers have another place
                    for (var i = 0; i < messageContainer.count(); i++) {
                        var bubble = messageContainer.at(i);
                        if (!bubble.sender) continue;
                        bubble.showReactions(matrixApi.reactions(roomId, bubble.eventId));
                        bubble.showReaders();
                    }
                }

                property bool compact: rootPane.compact
                property real faceSize: compact ? 64 : 84
                property real cardPadding: compact ? 12 : 16 // also next to the picture
                property real cardWidth: paneWidth - (compact ? 40 : 64)
                property real bubbleWidth: paneWidth * 0.8 // at most
                // On a card it is next to the picture of who wrote it
                property real contentWidth: nativeStyle ? cardWidth - faceSize - 3 * cardPadding : bubbleWidth - 40

                // Names have colors when more than one other person writes here.
                // That includes people who have since left the room.
                property bool groupChat: false
                property bool severalSenders: false
                property string otherSender: ""
                property bool showNames: groupChat || severalSenders

                // The message that is being reacted to, while the picker is open
                property string reactTo: ""

                property bool reactOwn: false   // it is ours, so it can be deleted
                property bool reactText: false  // and edited
                property bool reactPinned: false
                property int pinCount: 0        // pinned messages of the room
                property bool canCall: false    // one other person
                property string inCall: ""      // who is in the call of this chat now

                function pickReaction(eventId) {
                    if (eventId === "") return; // not sent yet
                    var bubble = findBubble(eventId);
                    if (!bubble || bubble.msgType === "m.deleted") return;
                    reactOwn = bubble.isOwn;
                    reactText = bubble.isOwn && bubble.msgType === "m.text";
                    reactPinned = matrixApi.isPinned(roomId, eventId);
                    reactTo = eventId;
                }

                function findBubble(eventId) {
                    for (var i = messageContainer.count() - 1; i >= 0; i--) {
                        if (messageContainer.at(i).eventId === eventId) return messageContainer.at(i);
                    }
                    return null;
                }

                // The message being edited. What was typed before comes back after it.
                property string editing: ""
                property string draftBefore: ""

                function startEdit(eventId) {
                    var bubble = findBubble(eventId);
                    if (!bubble) return;
                    replyingTo = "";
                    if (editing === "") draftBefore = draft;
                    editing = eventId;
                    setDraft(bubble.body, bubble.body.length);
                    messageField.requestFocus();
                }

                function endEdit() {
                    editing = "";
                    setDraft(draftBefore, draftBefore.length);
                    draftBefore = "";
                }

                function react(key) {
                    if (reactTo !== "") matrixApi.toggleReaction(roomId, reactTo, key);
                    reactTo = "";
                }

                // Where the cursor last was in the message box, as it may lose its
                // place when something else is tapped
                property int typedAt: 0
                property bool emojiOpen: false
                property variant emojiPanel: null   // made when it is first opened

                function toggleEmoji() {
                    reactTo = "";
                    attaching = false;
                    var atEnd = nearEnd();
                    emojiOpen = !emojiOpen;
                    if (emojiOpen && !emojiPanel) {
                        var made = emojiPanelDef.createObject();
                        emojiPlace.add(made);
                        emojiPanel = made;
                    }
                    if (emojiOpen && atEnd) pinToEnd(); // it would cover the newest messages
                    // At 0 with text behind it, the place was most likely lost
                    if (typedAt <= 0 || typedAt > draft.length) typedAt = draft.length;
                    goOnWriting();
                }

                // Back into the message box, where the cursor was. Not next to the panel on phones
                // without keys, as their keyboard needs the same place.
                function goOnWriting() {
                    var cursor = typedAt;
                    if (hasKeys || !emojiOpen) messageField.requestFocus();
                    if (draft !== "") messageField.editor.cursorPosition = cursor;
                    typedAt = cursor;
                }

                function typeEmoji(key) {
                    if (typedAt < 0 || typedAt > draft.length) typedAt = draft.length;
                    var text = draft.substring(0, typedAt) + key + draft.substring(typedAt);
                    setDraft(text, typedAt + key.length);
                    goOnWriting();
                }

                function setDraft(text, cursor) {
                    messageField.text = text;
                    draft = text;
                    typedAt = cursor;
                }

                // What was typed but not sent is kept for the next time
                property string owner: ""           // the account that this page belongs to
                property bool draftLoaded: false    // from here on, until the page is closed
                property string draftShown: ""      // as it was loaded

                function loadDraft() {
                    draftLoaded = true;
                    var saved = matrixApi.loadDraft(roomId, threadId);
                    if (!saved.text) return;
                    draftShown = saved.text;
                    setDraft(saved.text, saved.text.length);
                    mentions = saved.mentions || [];
                    var answered = saved.replyTo ? matrixApi.message(roomId, saved.replyTo) : {};
                    if (!answered.eventId || answered.msgType === "m.deleted") return;
                    var quote = matrixApi.quote(roomId, answered.eventId);
                    replyName = answered.sender === owner ? qsTr("yourself") : quote.name;
                    replyText = quote.text;
                    replyThread = answered.threadRoot || "";
                    replyingTo = answered.eventId;
                }

                function saveDraft() {
                    // Another account may be in use already
                    if (!draftLoaded || owner === "" || owner !== matrixApi.userId) return;
                    if (editing !== "") matrixApi.saveDraft(roomId, threadId, draftBefore, "", []);
                    else matrixApi.saveDraft(roomId, threadId, draft, replyingTo, mentions);
                }

                // The first message, if this page shows a thread and not the whole chat
                property string threadId: ""
                property variant parentPage: null

                // The message to show, if this page is about an old part of the chat. Nothing
                // new appears there, and nothing can be written.
                property string aroundId: ""
                property bool fillingAround: false

                // The room was replaced by a newer one
                property bool replaced: false
                property string newRoomId: ""
                property string newRoomAddress: ""

                // About the keys of people here: someone has a new one, or doesn't get ours
                property string keyNoteKind: ""
                property string keyNoteTitle: ""
                property string keyNoteText: ""

                function showKeyNote() {
                    var note = aroundId === "" ? matrixApi.keyNote(roomId) : {};
                    keyNoteTitle = note.title || "";
                    keyNoteText = note.text || "";
                    keyNoteKind = note.kind || "";
                }

                function showReplaced() {
                    var replacement = matrixApi.roomReplacement(roomId);
                    newRoomId = replacement.roomId;
                    newRoomAddress = replacement.address;
                    replaced = replacement.replaced;
                }

                function openNewRoom() {
                    if (newRoomId === "" || replacedDialog.waiting) return;
                    if (matrixApi.roomInfo(newRoomId).roomId) {
                        rootPane.goToRoom(newRoomId);
                        return;
                    }
                    replacedDialog.title = qsTr("New Room");
                    replacedDialog.address = newRoomAddress;
                    replacedDialog.name = roomName;
                    replacedDialog.body = qsTr("Join the room that replaces %1?").arg(roomName);
                    replacedDialog.show();
                }

                // Returns false for links that the phone should open. The others are opened once
                // the tap is over, as this page may go away then.
                property variant linkWaiting: null

                function openLink(link) {
                    var target = matrixApi.linkTarget(link);
                    if (!target.kind) return false;
                    linkWaiting = target;
                    accountService.wait(50, "link " + roomId);
                    return true;
                }

                function openWaitingLink() {
                    var target = linkWaiting;
                    linkWaiting = null;
                    if (!target) return;
                    if (target.kind === "user") {
                        if (target.id === matrixApi.userId) return;
                        personPage.show(roomId, target.id, "");
                    } else if (target.id === roomId) {
                        if (target.event !== "") jumpTo(target.event);
                    } else if (target.known) {
                        rootPane.goToRoom(target.id);
                    } else if (!replacedDialog.waiting) {
                        replacedDialog.title = qsTr("Join Room");
                        replacedDialog.address = target.address;
                        replacedDialog.name = target.id;
                        replacedDialog.body = qsTr("Join %1?").arg(target.id);
                        replacedDialog.show();
                    }
                }

                // Mentions: the people that fit what is typed after an @
                property int mentionAt: -1      // where the @ is, or -1
                property int mentionEnd: 0
                property string mentionShown: ""
                property variant mentions: []   // who was chosen: userId and text

                function findMentions() {
                    var at = messageField.editor.cursorPosition;
                    if (at < 0 || at > draft.length) at = draft.length;
                    var typed = /(?:^|[\s\x28])@([^\s@]{0,30})$/.exec(draft.substring(0, at));
                    if (!typed || !matrixApi.isGroupChat(roomId)) {
                        closeMentions();
                        return;
                    }
                    mentionAt = at - typed[1].length - 1;
                    mentionEnd = at;
                    var people = matrixApi.mentionCandidates(roomId, typed[1]);
                    var ids = "";
                    for (var i = 0; i < people.length; i++) ids += people[i].userId + " ";
                    if (ids === mentionShown) return;
                    // The rows are kept: removing one while it is tapped made the app crash
                    while (mentionRows.count() < 3) mentionRows.add(mentionDef.createObject());
                    for (var j = 0; j < 3; j++) {
                        mentionRows.at(j).userId = j < people.length ? people[j].userId : "";
                        mentionRows.at(j).name = j < people.length ? people[j].name : "";
                    }
                    mentionShown = ids;
                }

                function closeMentions() {
                    mentionAt = -1;
                    mentionShown = "";
                }

                property variant mentionPicked: null

                function pickMention(userId, name) {
                    mentionPicked = { userId: userId, name: name };
                    accountService.wait(50, "mention " + roomId); // once the tap is over
                }

                function addMention() {
                    var picked = mentionPicked;
                    mentionPicked = null;
                    if (!picked || mentionAt < 0) return;
                    var userId = picked.userId;
                    var text = "@" + picked.name;
                    var cursor = mentionAt + text.length + 1;
                    var changed = draft.substring(0, mentionAt) + text + " " + draft.substring(mentionEnd);
                    var chosen = mentions;
                    chosen.push({ userId: userId, text: text });
                    mentions = chosen;
                    closeMentions();
                    setDraft(changed, cursor);
                    messageField.requestFocus();
                    messageField.editor.cursorPosition = cursor;
                }

                // Whom the text mentions, and its formatting
                function takeMentions(tid, text) {
                    matrixApi.setMentions(tid, mentions, rootPane.markdownHtml(text));
                    mentions = [];
                    closeMentions();
                }

                function showAround() {
                    isPopulated = true;
                    encryption = matrixApi.roomEncryption(roomId);
                    loadingAround = true;
                    matrixApi.loadAround(roomId, aroundId);
                }

                property bool loadingAround: false
                property string jumpingTo: ""
                property int jumpTries: 0

                // Scroll to a message, or open it on a page of its own
                function jumpTo(eventId) {
                    var filled = false;
                    var waiting = morePending ? pendingOlder : [];
                    for (var i = 0; i < waiting.length; i++) {
                        if (waiting[i].eventId !== eventId) continue;
                        unpin();
                        while (morePending && !findBubble(eventId)) fillMore();
                        filled = true;
                        break;
                    }
                    if (filled && findBubble(eventId)) {
                        jumpingTo = eventId;
                        jumpTries = 0;
                        accountService.wait(500, "jump " + eventId); // once the page has settled
                        return;
                    }
                    if (!findBubble(eventId)) {
                        rootPane.openAround(chatPage, eventId);
                        return;
                    }
                    jumpingTo = eventId;
                    jumpTries = 0;
                    tryJump();
                }

                function tryJump() {
                    var bubble = findBubble(jumpingTo);
                    if (!bubble) {
                        jumpingTo = "";
                        return;
                    }
                    var top = bubble.top();
                    // A new page has no positions yet
                    if (top <= 0 && messageContainer.indexOf(bubble) > 0 && jumpTries < 10) {
                        jumpTries++;
                        accountService.wait(200, "jump " + jumpingTo);
                        return;
                    }
                    unpin();
                    chatScrollView.scrollToPoint(0, Math.max(0, messagesPlace.layoutFrame.y + top - 160), ScrollAnimation.Smooth);
                    bubble.flash();
                    jumpingTo = "";
                }

                function belongs(m) {
                    if (aroundId !== "") return fillingAround;
                    // Answers in a thread only appear there
                    if (threadId === "") return !m.threadRoot;
                    return m.eventId === threadId || m.threadRoot === threadId;
                }

                // Threads with something new, the newest last: root and eventId. They are named
                // above the message box, as nothing else in the chat would show it.
                property variant threadNews: []
                property string threadNewsText: ""
                property int unreadBefore: 0

                function noteThread(rootId, eventId) {
                    var news = [];
                    for (var i = 0; i < threadNews.length; i++) {
                        if (threadNews[i].root !== rootId) news.push(threadNews[i]);
                    }
                    if (eventId !== "") news.push({ root: rootId, eventId: eventId });
                    threadNews = news;
                    if (news.length === 0) {
                        threadNewsText = "";
                        return;
                    }
                    var quote = matrixApi.quote(roomId, news[news.length - 1].eventId);
                    threadNewsText = quote.name + ": " + quote.text;
                }

                function threadSeen(rootId) {
                    noteThread(rootId, "");
                }

                function showThread() {
                    isPopulated = true;
                    loadDraft();
                    encryption = matrixApi.roomEncryption(roomId);
                    typing = matrixApi.typingText(roomId);
                    addBubbles(matrixApi.threadMessages(roomId, threadId), false);
                    showFailed();
                    matrixApi.loadThread(roomId, threadId);
                }

                // The message being answered
                property string replyingTo: ""
                property string replyThread: ""  // the thread it is in, if any
                property string replyName: ""
                property string replyText: ""

                function startReply(eventId) {
                    var bubble = findBubble(eventId);
                    if (!bubble) return;
                    if (editing !== "") endEdit();
                    var quote = matrixApi.quote(roomId, eventId);
                    replyName = bubble.isOwn ? qsTr("yourself") : quote.name;
                    replyText = quote.text;
                    replyThread = bubble.threadRoot;
                    replyingTo = eventId;
                    messageField.requestFocus();
                }

                // What the next message belongs to. It is only used once.
                function takeReply() {
                    var target = {
                        replyTo: replyingTo,
                        threadRoot: threadId !== "" ? threadId : replyingTo !== "" ? replyThread : ""
                    };
                    replyingTo = "";
                    return target;
                }

                // eventId was loaded or changed, or empty for all
                function refreshQuotes(eventId) {
                    for (var i = 0; i < messageContainer.count(); i++) {
                        var bubble = messageContainer.at(i);
                        if (bubble.sender && bubble.quoteId !== "" && (eventId === "" || bubble.quoteId === eventId))
                            bubble.showQuote();
                    }
                }

                property bool takenAgain: false // the messages on screen are being replaced
                property string typing: ""     // "Anna is typing..."
                property string presence: ""   // "Last seen 5 min ago", in a direct chat
                property string encryption: "" // "encrypted", "plain", or not known

                function refreshWarnings() {
                    for (var i = 0; i < messageContainer.count(); i++) {
                        var bubble = messageContainer.at(i);
                        // Day headings and status lines have no sender
                        if (bubble.sender && !bubble.isOwn && bubble.eventId !== "")
                            bubble.warning = matrixApi.messageWarning(bubble.eventId);
                    }
                }

                // The newest bubble, for grouping messages by sender and day
                property string lastSender: ""
                property double lastTime: 0

                function goBack() {
                    saveDraft();
                    draftLoaded = false;
                    if (videoWaiting) sendVideo(""); // it would be lost with this page
                    if (recording) {
                        recording = false;
                        voiceRecorder.cancel();
                    }
                    if (parentPage) {
                        rootPane.openChat = parentPage;
                    } else {
                        matrixApi.setCurrentRoom("");
                        rootPane.openChat = null;
                    }
                    nav.pop();
                }

                function startRecording() {
                    matrixApi.stopAudio();
                    recording = true;
                    voiceRecorder.start();
                }

                function sendRecording() {
                    recording = false;
                    voicePending = true;
                    voiceRecorder.stop();
                }

                // Older messages. The oldest one shown is where they continue.
                property double oldestTime: 0
                property string oldestId: ""
                property bool moreHistory: false
                property bool loadingOlder: false
                property real messagesHeight: 0
                property bool keepPlace: false

                function loadOlder() {
                    if (loadingOlder || oldestId === "") return;
                    loadingOlder = true;
                    matrixApi.loadOlderMessages(roomId, oldestTime, oldestId);
                }

                // Loaded messages that are not on the page yet, see messagesReceived
                property variant pendingOlder: []
                property bool morePending: false
                property double openedAt: 0

                // When the user comes near the oldest message on the page
                function fillIfNear() {
                    if (!morePending || pinned || settling > 0) return;
                    var area = chatScrollView.viewableArea;
                    if (area.height > 0 && area.y < area.height * 0.6) fillMore();
                }

                function fillMore() {
                    var waiting = pendingOlder;
                    var cut = Math.max(0, waiting.length - 10);
                    pendingOlder = waiting.slice(0, cut);
                    morePending = cut > 0;
                    var now = [];
                    for (var i = cut; i < waiting.length; i++) {
                        // It may have been edited, unlocked or deleted since
                        var m = waiting[i].msgType === "m.status" ? waiting[i] : matrixApi.message(roomId, waiting[i].eventId);
                        if (m.eventId) now.push(m);
                    }
                    addOlder(now);
                }

                // Stay at the end, however long the messages take to get their size, until the
                // user touches the chat. A chat opens like this, and new messages do it too.
                property bool pinned: false
                property int pinChecks: 0
                property string pinId: ""

                // Scrolling with the trackpad is not a touch, so notice it by the end moving
                // out of view while the messages keep their size
                property real pinnedEnd: 0
                property real pinnedHeight: -1

                function noteMoved() {
                    if (pinned) {
                        var area = chatScrollView.viewableArea;
                        var end = area.y + area.height;
                        if (messagesHeight !== pinnedHeight || end > pinnedEnd) {
                            pinnedHeight = messagesHeight;
                            pinnedEnd = end;
                        } else if (end < pinnedEnd - 40) {
                            unpin();
                        }
                    }
                    fillIfNear();
                }

                function pinToEnd() {
                    pinned = true;
                    pinnedHeight = -1;
                    settling = 0;
                    pinChecks = 0;
                    pinId = "pin " + Date.now() + " " + roomId;
                    checkPin();
                }

                function checkPin() {
                    noteMoved();
                    if (!pinned) return;
                    // Far past the end: the phone stops at the end by itself. A calculated
                    // position is wrong while the page is still growing.
                    chatScrollView.scrollToPoint(0, 999999, ScrollAnimation.None);
                    var waits = [50, 50, 100, 200, 400, 700, 1000];
                    if (pinChecks < waits.length) {
                        accountService.wait(waits[pinChecks], pinId);
                        pinChecks++;
                        return;
                    }
                    var area = chatScrollView.viewableArea;
                    matrixApi.addToLog("Position: at " + Math.round(area.y) + ", showing " + Math.round(area.height) +
                                       " of " + Math.round(chatEnd()) + ", " + messageContainer.count() + " items");
                    // Too few to fill the screen
                    if (morePending && chatEnd() < area.height * 1.3) fillMore();
                }

                // The user is in charge
                function unpin() {
                    pinned = false;
                    settling = 0;
                }

                function chatEnd() {
                    return messagesPlace.layoutFrame.y + messagesPlace.layoutFrame.height;
                }

                // Older messages were added above: keep the distance to the end. The page may
                // not know its new size at the first try, so it is checked a few times.
                property real holdDistance: 0
                property int settling: 0
                property string settleId: ""

                function startSettling() {
                    settling = 4;
                    settleId = "settle " + Date.now() + " " + roomId;
                    settle();
                }

                function settle() {
                    if (settling <= 0) return;
                    settling--;
                    var want = Math.max(0, chatEnd() - holdDistance);
                    if (Math.abs(chatScrollView.viewableArea.y - want) > 3) chatScrollView.scrollToPoint(0, want, ScrollAnimation.None);
                    if (settling > 0) accountService.wait(settling === 3 ? 30 : 100, settleId);
                    else fillIfNear();
                }

                function noteOldest(messages) {
                    if (messages.length > 0) {
                        oldestTime = messages[0].timestamp;
                        oldestId = messages[0].eventId;
                    } else if (oldestId === "") {
                        // Nothing but answers in threads so far: there may be more before them
                        oldestTime = Date.now();
                        oldestId = "$";
                    }
                    moreHistory = oldestId !== "" && matrixApi.hasOlderMessages(roomId, oldestTime, oldestId);
                }

                function addOlder(messages) {
                    var items = [];
                    var time = 0;
                    var sender = "";
                    var day = "";
                    for (var i = 0; i < messages.length; i++) {
                        var m = messages[i];
                        if (hasEvent(m.eventId)) continue;
                        if (dayText(m.timestamp) !== day) {
                            day = dayText(m.timestamp);
                            items.push(newLine(day, "", false));
                            sender = "";
                        }
                        if (m.msgType === "m.status") {
                            items.push(newLine(m.body, m.eventId, true));
                            sender = "";
                        } else {
                            var bubble = createBubble(m);
                            noteSender(bubble);
                            bubble.firstInGroup = (bubble.sender !== sender || m.timestamp - time > 600000);
                            sender = bubble.sender;
                            items.push(bubble);
                        }
                        time = m.timestamp;
                    }
                    if (items.length === 0) return;

                    // The heading above the messages so far may be for the same day
                    if (messageContainer.count() > 0) {
                        var first = messageContainer.at(0);
                        if (first.isDay && first.text === day) messageContainer.remove(first);
                    }
                    keepPlace = true;
                    holdDistance = chatEnd() - chatScrollView.viewableArea.y;
                    for (var j = 0; j < items.length; j++) messageContainer.insert(j, items[j]);
                    joinCards();
                }

                // Reading older messages shouldn't be interrupted by new ones
                function nearEnd() {
                    var area = chatScrollView.viewableArea;
                    return area.height === 0 || area.y + area.height > messagesHeight - 300;
                }

                property bool attaching: false  // the menu of the paper clip is open
                property double lastPing: 0

                function sendPing() {
                    if (Date.now() - lastPing < 5000) {
                        sendFailedToast.body = qsTr("Give them a moment before the next ping.");
                        sendFailedToast.show();
                        return;
                    }
                    lastPing = Date.now();
                    sendText(matrixApi.pingText());
                }

                // A chosen file, until it is sent. What is in the message box goes with it.
                property string heldPath: ""
                property string heldKind: ""    // "m.image", "m.video" or "m.file"

                function holdFile(path, kind) {
                    if (editing !== "") endEdit();
                    heldKind = kind;
                    heldPhotos = [];
                    heldPath = path;
                }

                property variant heldPhotos: [] // if several were chosen, all of them
                property int mostPhotos: 20

                function holdPhotos(paths) {
                    var some = [];
                    for (var i = 0; i < paths.length && i < mostPhotos; i++) some.push(paths[i]);
                    if (some.length === 0) return;
                    holdFile(some[0], "m.image");
                    if (some.length > 1) heldPhotos = some;
                    if (paths.length > mostPhotos) {
                        sendFailedToast.body = qsTr("Only the first %1 photos were taken. Send the others after these.").arg(mostPhotos);
                        sendFailedToast.show();
                    }
                }

                function sendPhotos(paths, caption) {
                    var target = takeReply();
                    var ids = [];
                    for (var i = 0; i < paths.length; i++) {
                        ids.push("txn" + Date.now() + "p" + i);
                        if (i === 0) takeMentions(ids[0], caption);
                        addOptimisticMedia(paths[i], "m.image", ids[i],
                            { replyTo: i === 0 ? target.replyTo : "", threadRoot: target.threadRoot },
                            paths[i].substring(paths[i].lastIndexOf("/") + 1) + (i === 0 && caption !== "" ? "\n" + caption : ""));
                    }
                    matrixApi.sendPhotos(roomId, paths, ids, target.replyTo, target.threadRoot, caption);
                }

                function sendHeld() {
                    var path = heldPath;
                    var photos = heldPhotos;
                    var caption = draft.replace(/^\s+|\s+$/g, "");
                    heldPath = "";
                    heldPhotos = [];
                    messageField.text = "";
                    draft = "";
                    typedAt = 0;
                    if (photos.length > 1) sendPhotos(photos, caption);
                    else sendFile(path, heldKind, caption);
                    saveDraft(); // there is none now
                }

                function sendDraft() {
                    var body = draft;
                    if (heldPath !== "" && editing === "") {
                        sendHeld();
                        return;
                    }
                    if (body.replace(/\s/g, "") === "") return;
                    if (editing !== "") {
                        var bubbleNow = findBubble(editing);
                        if (!bubbleNow || bubbleNow.body !== body) {
                            var editId = "txn" + Date.now();
                            takeMentions(editId, body);
                            matrixApi.editMessage(roomId, editing, body, editId);
                        }
                        endEdit();
                        return;
                    }
                    messageField.text = "";
                    draft = "";
                    typedAt = 0;
                    sendText(body, true);
                    saveDraft(); // there is none now
                }

                // written: it comes from the message box
                function sendText(body, written) {
                    var tid = "txn" + Date.now();
                    if (written) takeMentions(tid, body);
                    var bubble = bubbleDef.createObject();
                    bubble.sender = matrixApi.userId;
                    bubble.body = body;
                    bubble.isOwn = true;
                    bubble.txnId = tid;
                    bubble.sendStatus = 0;
                    var target = takeReply();
                    bubble.replyTo = target.replyTo;
                    bubble.threadRoot = target.threadRoot;
                    bubble.showQuote();
                    bubble.showSender();
                    placeBubble(bubble);
                    bubble.slideIn();
                    scrollToEnd(true);
                    matrixApi.sendMessage(roomId, body, tid, target.replyTo, target.threadRoot);
                }

                function scrollToEnd(animate) {
                    if (!animate) {
                        pinToEnd();
                        return;
                    }
                    // The new message has no size yet. Scrolling before it has made the
                    // page flash, so wait for that; see messagesPlace.
                    following = true;
                    followId = "follow " + Date.now() + " " + roomId;
                    accountService.wait(300, followId); // in case the size stays the same
                }

                property bool following: false
                property string followId: ""

                function goToEnd() {
                    if (!following) return;
                    following = false;
                    settling = 0;
                    pinned = true;
                    pinId = ""; // the checks would cut the movement short
                    var shown = chatScrollView.viewableArea.height;
                    chatScrollView.scrollToPoint(0, shown > 0 ? Math.max(0, chatEnd() - shown) : 999999, ScrollAnimation.Smooth);
                }

                function hasEvent(eventId) {
                    if (eventId === "") return false;
                    for (var i = messageContainer.count() - 1; i >= 0; i--) {
                        if (messageContainer.at(i).eventId === eventId) return true;
                    }
                    return false;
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

                // "Anna joined": a small line instead of a bubble
                function placeStatus(m) {
                    placeDay(m.timestamp);
                    var line = newLine(m.body, m.eventId, true);
                    messageContainer.add(line);
                    lastSender = ""; // the next bubble starts a new group
                    lastTime = m.timestamp;
                }

                function placeDay(time) {
                    if (lastTime === 0 || new Date(time).toDateString() !== new Date(lastTime).toDateString()) {
                        messageContainer.add(newLine(dayText(time), "", false));
                        lastSender = "";
                    }
                }

                // A day heading, or a small status line that belongs to an event
                function newLine(text, eventId, small) {
                    var line = dayDef.createObject();
                    line.text = text;
                    line.eventId = eventId;
                    line.small = small;
                    line.isDay = !small;
                    return line;
                }

                function noteSender(bubble) {
                    if (bubble.isOwn) return;
                    if (otherSender === "") otherSender = bubble.sender;
                    else if (otherSender !== bubble.sender) severalSenders = true;
                }

                // Add a bubble at the end, with a day heading if the day changed.
                // Several in a row share a card, with the sender's name on the first.
                function placeBubble(bubble) {
                    noteSender(bubble);
                    if (bubble.timestamp <= 0) bubble.timestamp = Date.now();
                    var time = bubble.timestamp;
                    placeDay(time);
                    bubble.firstInGroup = (bubble.sender !== lastSender || time - lastTime > 600000);
                    if (!bubble.firstInGroup && messageContainer.count() > 0) {
                        var before = messageContainer.at(messageContainer.count() - 1);
                        if (before.sender) before.lastInGroup = false;
                        else bubble.firstInGroup = true;
                    }
                    lastSender = bubble.sender;
                    lastTime = time;
                    messageContainer.add(bubble);
                }

                // Which messages begin and end a card, after some were added in between or removed
                function joinCards() {
                    var before = null;
                    for (var i = 0; i < messageContainer.count(); i++) {
                        var item = messageContainer.at(i);
                        if (!item.sender) { // a day heading or status line
                            before = null;
                            continue;
                        }
                        item.firstInGroup = !before || before.sender !== item.sender ||
                                            item.timestamp - before.timestamp > 600000;
                        if (before) before.lastInGroup = item.firstInGroup;
                        item.lastInGroup = true;
                        before = item;
                    }
                }

                function showFullImage(path, name) {
                    fullScreenPage.path = path;
                    fullScreenPage.name = name;
                    fullScreenImage.imageSource = path;
                    fullScreenScroll.zoomToPoint(0, 0, 1, ScrollAnimation.None);
                    fullScreenSheet.open();
                }

                function createBubble(m) {
                    var bubble = bubbleDef.createObject();
                    bubble.sender      = m.sender  || "";
                    // The body last, as each change reads the formatted text again
                    bubble.msgType     = m.msgType || "m.text";
                    bubble.formatted   = m.formatted || "";
                    bubble.body        = m.body    || "";
                    bubble.addParts();
                    bubble.mediaUrl    = m.url     || "";
                    bubble.audioDuration = m.duration || 0;
                    bubble.isOwn       = (m.sender === matrixApi.userId);
                    bubble.timestamp   = m.timestamp || 0;
                    bubble.eventId     = m.eventId || "";
                    bubble.edited      = m.edited === 1;
                    bubble.replyTo     = m.replyTo || "";
                    bubble.threadRoot  = m.threadRoot || "";
                    if (threadId === "" && bubble.eventId !== "") bubble.threadSize = matrixApi.threadSize(bubble.eventId);
                    bubble.showQuote();
                    if (bubble.isOwn) {
                        bubble.sendStatus = (m.readByOthers === 1) ? 2 : 1;
                        bubble.showReaders();
                    } else {
                        bubble.warning = matrixApi.messageWarning(bubble.eventId);
                    }

                    bubble.showSender();

                    var reactions = matrixApi.reactions(roomId, bubble.eventId);
                    if (reactions.length > 0) bubble.showReactions(reactions);

                    if (bubble.msgType === "m.image" && bubble.mediaUrl.indexOf("mxc://") === 0) {
                        bubble.loadPhoto();
                    }
                    if (bubble.msgType === "m.video" && m.thumbnail) {
                        bubble.thumbUrl = m.thumbnail;
                        var preview = matrixApi.localMediaUrl(m.thumbnail);
                        if (preview !== "") bubble.showPreview(preview);
                    }
                    if (bubble.msgType === "m.audio") {
                        var audioSrc = bubble.mediaUrl;
                        if (audioSrc.indexOf("mxc://") === 0) {
                            var cachedAudio = matrixApi.localMediaUrl(audioSrc);
                            if (cachedAudio !== "") bubble.setAudioPath(cachedAudio);
                        } else if (audioSrc.indexOf("file://") === 0) {
                            bubble.setAudioPath(audioSrc);
                        }
                    }
                    return bubble;
                }

                function addBubbles(messages, animate) {
                    groupChat = matrixApi.isGroupChat(roomId);
                    var follow = !animate || nearEnd();
                    var before = messageContainer.count();
                    for (var i = 0; i < messages.length; i++) {
                        if (!belongs(messages[i])) continue;
                        if (animate && hasEvent(messages[i].eventId || "")) continue;
                        if (messages[i].msgType === "m.status") placeStatus(messages[i]);
                        else {
                            var bubble = createBubble(messages[i]);
                            placeBubble(bubble);
                            if (animate && follow) bubble.slideIn();
                        }
                    }
                    if (follow && messageContainer.count() > before) scrollToEnd(animate);
                }

                // Messages that could not be sent, from when this chat was open before
                function showFailed() {
                    if (aroundId !== "") return;
                    var failed = matrixApi.failedMessages(roomId);
                    for (var i = 0; i < failed.length; i++) {
                        if (!belongs(failed[i]) || findUnsent(failed[i].txnId)) continue;
                        var bubble = createBubble(failed[i]);
                        bubble.txnId = failed[i].txnId;
                        bubble.sendStatus = 3;
                        if (bubble.msgType === "m.image" && bubble.mediaUrl.indexOf("file://") === 0) bubble.updateImage(bubble.mediaUrl);
                        if (failed[i].previewPath) bubble.showPreview(failed[i].previewPath);
                        placeBubble(bubble);
                    }
                    if (failed.length > 0) scrollToEnd(false);
                }

                function removeUnsent(txnId) {
                    var bubble = findUnsent(txnId);
                    if (!bubble) return;
                    messageContainer.remove(bubble);
                    joinCards();
                }

                function findUnsent(txnId) {
                    for (var i = messageContainer.count() - 1; i >= 0; i--) {
                        if (messageContainer.at(i).txnId === txnId) return messageContainer.at(i);
                    }
                    return null;
                }

                // kind is as for heldKind
                function sendFile(path, kind, caption) {
                    var tid = "txn" + Date.now();
                    takeMentions(tid, caption);
                    var target = takeReply();
                    var bubble = addOptimisticMedia(path, kind, tid, target,
                        path.substring(path.lastIndexOf("/") + 1) + (caption !== "" ? "\n" + caption : ""));
                    if (kind !== "m.video") {
                        matrixApi.uploadFile(roomId, path, tid, target.replyTo, target.threadRoot,
                                             kind === "m.image" ? "" : kind, "", caption);
                        return;
                    }
                    // It goes on when the preview is ready, or could not be made
                    if (videoWaiting) sendVideo(""); // the one before
                    videoWaiting = { id: tid, path: path, target: target, caption: caption };
                    preparingVideo = true;
                    videoPreview.make(path, previewWindow, tid);
                }

                property variant videoWaiting: null
                property bool preparingVideo: false

                function sendVideo(preview) {
                    var video = videoWaiting;
                    preparingVideo = false;
                    videoWaiting = null;
                    if (preview !== "") {
                        for (var i = messageContainer.count() - 1; i >= 0; i--) {
                            if (messageContainer.at(i).txnId === video.id) messageContainer.at(i).showPreview("file://" + preview);
                        }
                    }
                    matrixApi.uploadFile(roomId, video.path, video.id, video.target.replyTo, video.target.threadRoot, "m.video", preview, video.caption);
                }

                function addOptimisticMedia(path, type, tid, target, name) {
                    var bubble = bubbleDef.createObject();
                    bubble.sender = matrixApi.userId;
                    bubble.isOwn = true;
                    bubble.txnId = tid;
                    bubble.sendStatus = 0;
                    bubble.msgType = type;
                    bubble.addParts();
                    bubble.body = name || "";
                    bubble.replyTo = target.replyTo;
                    bubble.threadRoot = target.threadRoot;
                    bubble.showQuote();
                    bubble.showSender();
                    
                    var fullPath = path;
                    if (fullPath.indexOf("/") === 0) fullPath = "file://" + fullPath;
                    bubble.mediaUrl = fullPath;
                    
                    if (type === "m.image") bubble.updateImage(fullPath);
                    if (type === "m.audio") bubble.setAudioPath(fullPath);
                    placeBubble(bubble);
                    bubble.slideIn();
                    scrollToEnd(true);
                    return bubble;
                }
                
                onShouldPopulateChanged: {
                    console.log("QML: onShouldPopulateChanged roomId=" + roomId + " shouldPopulate=" + shouldPopulate + " isPopulated=" + isPopulated);
                    if (!shouldPopulate || roomId === "" || isPopulated) return;
                    shouldPopulate = false;
                    loadDraft();
                    encryption = matrixApi.roomEncryption(roomId);
                    typing = matrixApi.typingText(roomId);
                    presence = matrixApi.presenceText(roomId);
                    showReplaced();
                    showKeyNote();
                    canCall = matrixApi.isDirectChat(roomId);
                    inCall = matrixApi.callPeople(roomId);
                    matrixApi.fetchCallMembers(roomId);
                    pinCount = matrixApi.pinnedCount(roomId);
                    matrixApi.fetchMessages(roomId);
                }
                
                titleBar: TitleBar {
                    kind: TitleBarKind.FreeForm
                    scrollBehavior: TitleBarScrollBehavior.Sticky
                    kindProperties: FreeFormTitleBarKindProperties {
                        Container {
                            layout: DockLayout {}
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill

                            ImageView {
                                imageSource: rootPane.art + "header.png"
                                scalingMethod: ScalingMethod.Fill
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                            }
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                ImageButton {
                                    defaultImageSource: "asset:///images/btn_back.png"
                                    preferredWidth: 90; preferredHeight: 90
                                    verticalAlignment: VerticalAlignment.Center
                                    onClicked: { chatPage.goBack(); }
                                }
                                ImageView {
                                    id: chatAvatar
                                    preferredWidth: 112
                                    scalingMethod: ScalingMethod.AspectFill
                                    verticalAlignment: VerticalAlignment.Fill
                                    imageSource: chatPage.avatarPath !== "" ? chatPage.avatarPath
                                                                            : "asset:///images/default_avatar.png"
                                    gestureHandlers: [
                                        TapHandler { onTapped: { detailsPage.show(chatPage); } }
                                    ]
                                }

                                Container {
                                    verticalAlignment: VerticalAlignment.Center
                                    leftMargin: 15
                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                    gestureHandlers: [
                                        TapHandler { onTapped: { detailsPage.show(chatPage); } }
                                    ]
                                    Label {
                                        text: chatPage.threadId !== "" ? qsTr("Thread in %1").arg(chatPage.roomName !== "" ? chatPage.roomName : chatPage.roomId) : chatPage.aroundId !== "" ? qsTr("Earlier in %1").arg(chatPage.roomName !== "" ? chatPage.roomName : chatPage.roomId) : (chatPage.roomName !== "" ? chatPage.roomName : chatPage.roomId)
                                        textStyle.color: Color.White
                                        textStyle.fontSize: FontSize.Large
                                        bottomMargin: 0
                                    }
                                    Label {
                                        visible: text !== ""
                                        text: chatPage.inCall !== "" ? qsTr("In a call: %1").arg(chatPage.inCall) : chatPage.typing !== "" ? chatPage.typing : chatPage.presence
                                        textFormat: TextFormat.Plain
                                        textStyle.base: rootPane.emojiStyle
                                        textStyle.color: Color.White
                                        textStyle.fontSize: FontSize.XSmall
                                        topMargin: 0
                                    }
                                }
                                Container {
                                    visible: chatPage.canCall && call.allowed
                                    verticalAlignment: VerticalAlignment.Center
                                    leftPadding: 16; rightPadding: 8; topPadding: 16; bottomPadding: 16
                                    gestureHandlers: [
                                        TapHandler { onTapped: { call.begin(chatPage.roomId, true); } }
                                    ]
                                    Label {
                                        text: "\uD83D\uDCF9"
                                        textStyle.base: rootPane.emojiStyle
                                        textStyle.fontSize: FontSize.Large
                                    }
                                }
                                Container {
                                    visible: call.allowed
                                    verticalAlignment: VerticalAlignment.Center
                                    leftPadding: 16; rightPadding: 4; topPadding: 16; bottomPadding: 16
                                    gestureHandlers: [
                                        TapHandler { onTapped: { if (chatPage.canCall || chatPage.inCall !== "") call.begin(chatPage.roomId, false); else groupCallDialog.show(); } }
                                    ]
                                    Label {
                                        text: "\uD83D\uDCDE"
                                        textStyle.base: rootPane.emojiStyle
                                        textStyle.fontSize: FontSize.Large
                                    }
                                }
                                Container {
                                    visible: chatPage.pinCount > 0
                                    verticalAlignment: VerticalAlignment.Center
                                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                    leftPadding: 16; rightPadding: 4; topPadding: 16; bottomPadding: 16
                                    gestureHandlers: [
                                        TapHandler { onTapped: { pinsPage.show(chatPage.roomId); } }
                                    ]
                                    Label {
                                        text: "\uD83D\uDCCC"
                                        textStyle.base: rootPane.emojiStyle
                                        textStyle.fontSize: FontSize.Large
                                        rightMargin: 0
                                    }
                                    Label {
                                        text: chatPage.pinCount
                                        textStyle.color: Color.White
                                        textStyle.fontSize: FontSize.Small
                                        verticalAlignment: VerticalAlignment.Center
                                        leftMargin: 4
                                    }
                                }
                                Container {
                                    visible: chatPage.encryption === "encrypted"
                                    verticalAlignment: VerticalAlignment.Center
                                    leftPadding: 20; rightPadding: 24; topPadding: 16; bottomPadding: 16
                                    onTouch: { if (event.isUp()) encryptionDialog.show(); }
                                    Label {
                                        text: "\uD83D\uDD12"
                                        textStyle.base: rootPane.emojiStyle
                                        textStyle.fontSize: FontSize.Large
                                    }
                                }
                            }
                        }
                    }
                }

                // Everything it held is in the title bar and the message box
                actionBarVisibility: ChromeVisibility.Hidden

                attachedObjects: [
                    // Keep these loaded. A card changes its background when another message
                    // joins it, and would be blank for a moment.
                    ImageTracker { imageSource: "asset:///images/card_mid_" + (chatPage.dark ? "dark" : "light") + ".amd" },
                    ImageTracker { imageSource: "asset:///images/card_out_" + (chatPage.dark ? "dark" : "light") + ".amd" },
                    ImageTracker { imageSource: rootPane.art + "card_in_" + (chatPage.dark ? "dark" : "light") + ".amd" },
                    Sheet {
                        id: fullScreenSheet
                        Page {
                            id: fullScreenPage
                            property string path: ""
                            property string name: ""
                            // Of the space for the photo; it fills this before zooming in
                            property real spaceWidth: 720
                            property real spaceHeight: 720
                            titleBar: TitleBar {
                                title: qsTr("Photo")
                                acceptAction: ActionItem {
                                    title: qsTr("Save")
                                    onTriggered: { accountService.savePhoto(fullScreenPage.path, fullScreenPage.name); }
                                }
                                dismissAction: ActionItem {
                                    title: qsTr("Close")
                                    onTriggered: fullScreenSheet.close()
                                }
                            }
                            Container {
                                layout: DockLayout {}
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                background: Color.Black
                                attachedObjects: [
                                    LayoutUpdateHandler {
                                        onLayoutFrameChanged: {
                                            if (layoutFrame.width <= 0 || layoutFrame.height <= 0) return;
                                            fullScreenPage.spaceWidth = layoutFrame.width;
                                            fullScreenPage.spaceHeight = layoutFrame.height;
                                        }
                                    }
                                ]
                                ScrollView {
                                    id: fullScreenScroll
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Fill
                                    scrollViewProperties {
                                        scrollMode: ScrollMode.Both
                                        pinchToZoomEnabled: true
                                        minContentScale: 1
                                        maxContentScale: 6
                                    }
                                    ImageView {
                                        id: fullScreenImage
                                        preferredWidth: fullScreenPage.spaceWidth
                                        preferredHeight: fullScreenPage.spaceHeight
                                        scalingMethod: ScalingMethod.AspectFit
                                        gestureHandlers: [
                                            // In where it is tapped, and out again
                                            DoubleTapHandler {
                                                onDoubleTapped: {
                                                    if (fullScreenScroll.contentScale > 1.2) fullScreenScroll.zoomToPoint(0, 0, 1);
                                                    else fullScreenScroll.zoomToPoint(event.x, event.y, 2.5);
                                                }
                                            }
                                        ]
                                    }
                                }
                            }
                        }
                    },
                    Sheet {
                        id: emojiSheet
                        Page {
                            titleBar: TitleBar {
                                title: qsTr("React")
                                dismissAction: ActionItem {
                                    title: qsTr("Cancel")
                                    onTriggered: { emojiSheet.close(); }
                                }
                            }
                            Container {
                                EmojiGrid {
                                    id: emojiGrid
                                    emojiBase: rootPane.emojiStyle
                                    font: chatBackground.emojiFont
                                    pressed: rootPane.accentTint("33")
                                    onPicked: {
                                        emojiSheet.close();
                                        chatPage.react(key);
                                    }
                                }
                            }
                        }
                    },
                    // The emoji below the message box
                    ComponentDefinition {
                        id: emojiPanelDef
                        EmojiPanel {
                            emojiBase: rootPane.emojiStyle
                            font: chatBackground.emojiFont
                            pressed: rootPane.accentTint("66")
                            cell: Math.min(chatPage.paneWidth / 10, 100)
                            onPicked: { chatPage.typeEmoji(key); }
                        }
                    },
                    // Someone to mention
                    ComponentDefinition {
                        id: mentionDef
                        Container {
                            property string userId: ""
                            property string name: ""
                            visible: userId !== ""
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            leftPadding: 24; rightPadding: 24; topPadding: 12; bottomPadding: 12
                            Label {
                                text: name
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.color: chatPage.textColor
                                verticalAlignment: VerticalAlignment.Center
                            }
                            Label {
                                text: userId
                                textFormat: TextFormat.Plain
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: chatPage.metaColor
                                verticalAlignment: VerticalAlignment.Center
                                leftMargin: 16
                            }
                            gestureHandlers: [
                                TapHandler { onTapped: { chatPage.pickMention(userId, name); } }
                            ]
                        }
                    },
                    // One of the usual reactions in the picker
                    ComponentDefinition {
                        id: quickDef
                        Container {
                            property string key: ""
                            property int place: 0
                            leftPadding: 14; rightPadding: 14; topPadding: 14; bottomPadding: 14
                            Label {
                                text: key
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.fontSize: FontSize.XLarge
                            }
                            gestureHandlers: [
                                TapHandler { onTapped: { chatPage.react(key); } },
                                LongPressHandler { onLongPressed: { quickPage.show(place, true); } }
                            ]
                        }
                    },
                    // Who has read one of our messages in a group: up to three faces, or two
                    // and how many more. Only in a bubble; a card has the ticks for it.
                    ComponentDefinition {
                        id: readersDef
                        Container {
                            property string eventId: ""
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            verticalAlignment: VerticalAlignment.Center
                            // Also room for the finger
                            leftPadding: 14; topPadding: 4; bottomPadding: 4
                            gestureHandlers: [
                                TapHandler { onTapped: { readersPage.show(chatPage.roomId, eventId); } }
                            ]
                        }
                    },
                    // Below a message that could not be sent
                    ComponentDefinition {
                        id: failedDef
                        Container {
                            id: failedRoot
                            property variant message: null
                            visible: message !== null && message.sendStatus === 3
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Container {
                                topPadding: 14; bottomPadding: 14; rightPadding: 30 // room for the finger
                                Label {
                                    text: qsTr("Try again")
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.fontWeight: FontWeight.Bold
                                    textStyle.color: Color.create(rootPane.accent)
                                }
                                gestureHandlers: [
                                    TapHandler { onTapped: { failedRoot.message.sendAgain(); } }
                                ]
                            }
                            Container {
                                topPadding: 14; bottomPadding: 14; leftPadding: 30; rightPadding: 14
                                Label {
                                    text: qsTr("Delete")
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.color: Color.create(chatPage.dark ? "#FF9A8A" : "#B3261E")
                                }
                                gestureHandlers: [
                                    TapHandler { onTapped: { failedRoot.message.forget(); } }
                                ]
                            }
                        }
                    },
                    ComponentDefinition {
                        id: readerFaceDef
                        ImageView {
                            preferredWidth: chatPage.compact ? 32 : 36
                            preferredHeight: chatPage.compact ? 32 : 36
                            scalingMethod: ScalingMethod.AspectFit
                            verticalAlignment: VerticalAlignment.Center
                            leftMargin: 0; rightMargin: 3
                        }
                    },
                    ComponentDefinition {
                        id: readerCountDef
                        Label {
                            textStyle.fontSize: FontSize.XXSmall
                            textStyle.fontWeight: FontWeight.Bold
                            textStyle.color: chatPage.ownMetaColor
                            verticalAlignment: VerticalAlignment.Center
                            leftMargin: 2; rightMargin: 0
                        }
                    },
                    // Holds up to four reactions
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
                            id: reactionRoot
                            property string eventId: ""
                            property string key: ""
                            property int count: 0
                            property bool mine: false
                            // The outer color is visible as a border
                            background: Color.create(mine ? rootPane.accent : (chatPage.dark ? "#3A444F" : "#C3CBD3"))
                            leftPadding: 2; rightPadding: 2; topPadding: 2; bottomPadding: 2
                            rightMargin: 8
                            Container {
                                background: chatPage.barColor
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                leftPadding: 12; rightPadding: 12; topPadding: 6; bottomPadding: 6
                                Label {
                                    // Some apps allow any text, or their own pictures
                                    text: reactionRoot.key.indexOf("mxc://") === 0 ? qsTr("Custom") : reactionRoot.key.substring(0, 20)
                                    textFormat: TextFormat.Plain
                                    textStyle.base: rootPane.emojiStyle
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.color: chatPage.textColor
                                    verticalAlignment: VerticalAlignment.Center
                                }
                                Label {
                                    text: reactionRoot.count
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.color: chatPage.textColor
                                    verticalAlignment: VerticalAlignment.Center
                                    leftMargin: 8
                                }
                            }
                            gestureHandlers: [
                                TapHandler {
                                    onTapped: { matrixApi.toggleReaction(chatPage.roomId, reactionRoot.eventId, reactionRoot.key); }
                                }
                            ]
                        }
                    },
                    ComponentDefinition {
                        id: dayDef
                        Container {
                            property alias text: dayLabel.text
                            property string eventId: ""
                            property bool small: false
                            property bool isDay: false
                            horizontalAlignment: HorizontalAlignment.Center
                            topPadding: small ? 12 : 24; bottomPadding: 4
                            Container {
                                layout: DockLayout {}
                                // Keeps the text readable on a photo
                                ImageView {
                                    visible: chatBackground.photo !== ""
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Fill
                                    imageSource: chatPage.dark ? "asset:///images/bubble_in_dark.amd" : "asset:///images/bubble_in_light.amd"
                                }
                                Container {
                                    leftPadding: 20; rightPadding: 20; topPadding: 6; bottomPadding: 6
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                    Label {
                                        id: dayLabel
                                        textFormat: TextFormat.Plain
                                        textStyle.fontSize: small ? FontSize.XXSmall : FontSize.XSmall
                                        textStyle.color: chatPage.metaColor
                                    }
                                }
                            }
                        }
                    },
                    // MessagePreview.qml copies its look for the page of the chat theme
                    ComponentDefinition {
                        id: bubbleDef
                        Container {
                            id: bubbleRoot
                            property string sender: ""
                            property string senderName: ""
                            property string warning: "" // e.g. "Not encrypted"
                            property string body: ""
                            property string formatted: ""   // as HTML, if it has formatting
                            property string msgType: "m.text"
                            property bool isFile: msgType === "m.file" || msgType === "m.video"
                            property bool fileLoading: false
                            property string thumbUrl: ""    // the preview of a video
                            property bool hasPreview: false
                            property bool isPing: msgType === "m.text" && body === matrixApi.pingText()
                            property string mediaUrl: ""
                            property bool isOwn: false
                            property double timestamp: 0
                            property int audioDuration: 0
                            property string eventId: ""
                            property string txnId: ""
                            property int sendStatus: 0 // 0=sending, 1=sent, 2=read, 3=failed
                            property bool firstInGroup: true
                            property bool lastInGroup: true
                            property string faceUrl: ""     // the picture of who wrote it
                            property string facePath: ""
                            property variant smallColor: isOwn && !chatPage.nativeStyle ? chatPage.ownMetaColor : chatPage.metaColor
                            property bool hasImage: false
                            property bool edited: false
                            property bool held: false // the finger is still down after a long press
                            property string replyTo: ""
                            property string threadRoot: ""
                            property int threadSize: 0 // answers, if it is the first of a thread
                            // The message quoted above this one: the one it answers, or else
                            // the first of its thread
                            property string quoteId: ""
                            property string quoteName: ""
                            property string quoteText: ""

                            function showSender() {
                                senderName = matrixApi.memberName(chatPage.roomId, sender);
                                faceUrl = matrixApi.memberAvatar(chatPage.roomId, sender);
                                facePath = faceUrl !== "" ? matrixApi.localMediaUrl(faceUrl) : "";
                            }

                            // Their profile. Does nothing for our own messages.
                            function showPerson() {
                                personPage.show(chatPage.roomId, sender, "");
                            }

                            // Where it is among the messages
                            function top() {
                                return bubblePlace.layoutFrame.y;
                            }

                            function flash() {
                                bubbleFlash.play();
                            }

                            // Comes in from below, for new messages
                            function slideIn() {
                                translationY = 90;
                                bubbleSlide.play();
                            }

                            // Most messages are only text. The rest is made when it is needed, as
                            // every part that exists takes time when a chat is opened.
                            function addParts() {
                                var def = msgType === "m.image" ? imageDef : msgType === "m.file" ? fileDef
                                        : msgType === "m.video" ? videoDef : msgType === "m.audio" ? audioDef : null;
                                if (def) mediaPlace.add(def.createObject());
                            }

                            attachedObjects: [
                                // What it answers. The accent color shows as a line on the left.
                                ComponentDefinition {
                                    id: quoteDef
                                    Container {
                                        visible: bubbleRoot.quoteId !== ""
                                        background: Color.create(rootPane.accent)
                                        leftPadding: 6
                                        topMargin: 4; bottomMargin: 8
                                        Container {
                                            background: chatPage.barColor
                                            leftPadding: 14; rightPadding: 14; topPadding: 6; bottomPadding: 6
                                            Label {
                                                visible: bubbleRoot.quoteName !== ""
                                                text: bubbleRoot.quoteName
                                                textFormat: TextFormat.Plain
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.fontWeight: FontWeight.Bold
                                                textStyle.color: Color.create(rootPane.accent)
                                                bottomMargin: 0
                                            }
                                            Label {
                                                text: bubbleRoot.quoteText
                                                textFormat: TextFormat.Plain
                                                multiline: true
                                                autoSize.maxLineCount: 2
                                                textStyle.base: rootPane.emojiStyle
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: chatPage.metaColor
                                                topMargin: 0
                                            }
                                        }
                                        gestureHandlers: [
                                            TapHandler {
                                                onTapped: {
                                                    if (bubbleRoot.threadRoot !== "" && chatPage.threadId === "")
                                                        rootPane.openThread(chatPage, bubbleRoot.threadRoot);
                                                    else
                                                        chatPage.jumpTo(bubbleRoot.quoteId);
                                                }
                                            }
                                        ]
                                    }
                                },
                                // A photo
                                ComponentDefinition {
                                    id: imageDef
                                    Container {
                                        visible: bubbleRoot.msgType === "m.image"
                                        layout: DockLayout {}
                                        background: chatPage.pageColor
                                        topMargin: 4
                                        Label {
                                            text: qsTr("Photo")
                                            visible: bubbleRoot.imagePath === ""
                                            textStyle.color: chatPage.metaColor
                                            horizontalAlignment: HorizontalAlignment.Center
                                            verticalAlignment: VerticalAlignment.Center
                                        }
                                        ImageView {
                                            imageSource: bubbleRoot.imagePath
                                            scalingMethod: ScalingMethod.AspectFill
                                            preferredWidth: chatPage.contentWidth
                                            preferredHeight: chatPage.contentWidth * (chatPage.compact ? 0.55 : 0.75)
                                        }
                                        onTouch: {
                                            if (event.isDown()) bubbleRoot.held = false;
                                            if (event.isUp() && bubbleRoot.hasImage && !bubbleRoot.held) {
                                                chatPage.showFullImage(matrixApi.localMediaUrl(bubbleRoot.mediaUrl) || bubbleRoot.imagePath, bubbleRoot.body.split("\n")[0]);
                                            }
                                        }
                                    }
                                },
                                // A file: its name and size, and what is written with it
                                ComponentDefinition {
                                    id: fileDef
                                    Container {
                                        visible: bubbleRoot.msgType === "m.file"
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
                                                text: bubbleRoot.body.split("\n")[0]
                                                textFormat: TextFormat.Plain
                                                multiline: true
                                                autoSize.maxLineCount: 3
                                                textStyle.color: chatPage.textColor
                                                bottomMargin: 0
                                            }
                                            Label {
                                                text: bubbleRoot.fileLoading ? qsTr("Downloading...")
                                                    : bubbleRoot.sizeText(bubbleRoot.audioDuration)
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: bubbleRoot.smallColor
                                                topMargin: 0
                                            }
                                        }
                                        gestureHandlers: [
                                            TapHandler { onTapped: { bubbleRoot.openFile(); } }
                                        ]
                                    }
                                },
                                // A video: its preview if there is one, and a button to play it
                                ComponentDefinition {
                                    id: videoDef
                                    Container {
                                        visible: bubbleRoot.msgType === "m.video"
                                        topMargin: 4
                                        Container {
                                            layout: DockLayout {}
                                            background: Color.create("#2A3038")
                                            ImageView {
                                                imageSource: bubbleRoot.previewPath
                                                visible: bubbleRoot.hasPreview
                                                scalingMethod: ScalingMethod.AspectFill
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                verticalAlignment: VerticalAlignment.Fill
                                            }
                                            Container {
                                                preferredWidth: chatPage.contentWidth
                                                preferredHeight: chatPage.contentWidth * (!bubbleRoot.hasPreview ? 0.35 : chatPage.compact ? 0.55 : 0.6)
                                            }
                                            ImageView {
                                                visible: !bubbleRoot.fileLoading
                                                imageSource: rootPane.art + "btn_play.png"
                                                preferredWidth: 110; preferredHeight: 110
                                                horizontalAlignment: HorizontalAlignment.Center
                                                verticalAlignment: VerticalAlignment.Center
                                            }
                                            ActivityIndicator {
                                                visible: bubbleRoot.fileLoading
                                                running: bubbleRoot.fileLoading
                                                preferredWidth: 110; preferredHeight: 110
                                                horizontalAlignment: HorizontalAlignment.Center
                                                verticalAlignment: VerticalAlignment.Center
                                            }
                                        }
                                        Label {
                                            text: bubbleRoot.fileLoading ? qsTr("Downloading...")
                                                : qsTr("Video  %1").arg(bubbleRoot.sizeText(bubbleRoot.audioDuration))
                                            textStyle.fontSize: FontSize.XSmall
                                            textStyle.color: bubbleRoot.smallColor
                                        }
                                        gestureHandlers: [
                                            TapHandler { onTapped: { bubbleRoot.openFile(); } }
                                        ]
                                    }
                                },
                                // A voice message
                                ComponentDefinition {
                                    id: audioDef
                                    Container {
                                        visible: bubbleRoot.msgType === "m.audio"
                                        preferredWidth: chatPage.contentWidth
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

                                        ImageButton {
                                            id: playButton
                                            property bool isCurrentlyPlaying: false
                                            defaultImageSource: isCurrentlyPlaying ? rootPane.art + "btn_pause.png" : rootPane.art + "btn_play.png"
                                            disabledImageSource: "asset:///images/btn_play_off.png"
                                            preferredWidth: 80; preferredHeight: 80
                                            verticalAlignment: VerticalAlignment.Center
                                            enabled: bubbleRoot.audioPath !== ""

                                            onClicked: {
                                                if (isCurrentlyPlaying) {
                                                    matrixApi.pauseAudio();
                                                } else {
                                                    matrixApi.playAudio(bubbleRoot.audioPath);
                                                }
                                            }

                                            onCreationCompleted: {
                                                matrixApi.audioPlaybackFinished.connect(function() {
                                                    isCurrentlyPlaying = false;
                                                });
                                                matrixApi.audioPlaybackStarted.connect(function(path) {
                                                    isCurrentlyPlaying = (path === bubbleRoot.audioPath);
                                                });
                                                matrixApi.audioPlaybackPaused.connect(function(path) {
                                                    if (path === bubbleRoot.audioPath) isCurrentlyPlaying = false;
                                                });
                                            }
                                        }

                                        Container {
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            verticalAlignment: VerticalAlignment.Center
                                            leftPadding: 16

                                            ProgressIndicator {
                                                fromValue: 0
                                                toValue: Math.max(bubbleRoot.audioDuration, 1)
                                                value: playButton.isCurrentlyPlaying ? matrixApi.audioPositionMs : 0
                                                horizontalAlignment: HorizontalAlignment.Fill
                                            }
                                            Label {
                                                text: bubbleRoot.audioPath === "" ? qsTr("Voice message")
                                                    : bubbleRoot.clock(playButton.isCurrentlyPlaying ? matrixApi.audioPositionMs : bubbleRoot.audioDuration)
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: bubbleRoot.smallColor
                                            }
                                        }
                                    }
                                },
                                LayoutUpdateHandler { id: bubblePlace }
                            ]
                            animations: [
                                TranslateTransition {
                                    id: bubbleSlide
                                    fromY: 90; toY: 0
                                    duration: 220
                                    easingCurve: StockCurve.QuadraticOut
                                    onEnded: { bubbleRoot.translationY = 0; }
                                    onStopped: { bubbleRoot.translationY = 0; }
                                },
                                FadeTransition {
                                    id: bubbleFlash
                                    delay: 400
                                    duration: 350
                                    fromOpacity: 1; toOpacity: 0.25
                                    repeatCount: 2
                                    onEnded: { bubbleRoot.opacity = 1; }
                                    onStopped: { bubbleRoot.opacity = 1; }
                                }
                            ]

                            function showQuote() {
                                var inThread = threadRoot !== "" && chatPage.threadId === "";
                                quoteId = replyTo !== "" ? replyTo : inThread ? threadRoot : "";
                                if (quoteId === "") return;
                                if (quotePlace.count() === 0) quotePlace.add(quoteDef.createObject());
                                var quote = matrixApi.quote(chatPage.roomId, quoteId);
                                quoteName = inThread ? (quote.name !== "" ? qsTr("In thread: %1").arg(quote.name) : qsTr("In thread")) : quote.name;
                                quoteText = quote.text;
                            }

                            function showReactions(reactions) {
                                reactionRows.removeAll();
                                reactionsBelow.removeAll();
                                var place = chatPage.nativeStyle ? reactionRows : reactionsBelow;
                                var row = null;
                                for (var i = 0; i < reactions.length; i++) {
                                    if (i % 4 === 0) {
                                        row = reactionRowDef.createObject();
                                        place.add(row);
                                    }
                                    var item = reactionDef.createObject();
                                    item.eventId = eventId;
                                    item.key = reactions[i].key;
                                    item.count = reactions[i].count;
                                    item.mine = reactions[i].mine;
                                    row.add(item);
                                }
                            }

                            property variant readersRow: null       // made when someone has read it
                            property string readersShown: ""        // what is in it, to notice changes
                            property string readersWaiting: ""      // pictures that are still loading

                            property variant failedRow: null        // made when it could not be sent
                            onSendStatusChanged: {
                                if (sendStatus !== 3 || failedRow) return;
                                var made = failedDef.createObject();
                                made.message = bubbleRoot;
                                bubbleParts.add(made);
                                failedRow = made;
                            }

                            function sendAgain() {
                                if (sendStatus !== 3) return;
                                sendStatus = 0; // first, as it can fail at once
                                if (!matrixApi.sendAgain(txnId)) sendStatus = 3;
                            }

                            function forget() {
                                if (sendStatus !== 3) return;
                                matrixApi.forgetFailed(txnId);
                                // Not from within the tap on a part of it
                                accountService.wait(1, "unsent " + txnId);
                            }

                            // Who has read it, if it is ours and in a group
                            function readers() {
                                return isOwn && eventId !== "" && matrixApi.isGroupChat(chatPage.roomId)
                                     ? matrixApi.readers(chatPage.roomId, eventId) : [];
                            }

                            function tickTapped() {
                                if (readers().length > 0) readersPage.show(chatPage.roomId, eventId);
                            }

                            // The ticks, and the faces in a bubble
                            function showReaders() {
                                if (!isOwn) return;
                                var userIds = readers();
                                if (userIds.length > 0) sendStatus = 2;
                                var faces = chatPage.nativeStyle ? [] : userIds.slice(0, userIds.length > 3 ? 2 : 3);
                                var paths = [];
                                var state = "";
                                readersWaiting = "";
                                for (var i = 0; i < faces.length; i++) {
                                    var url = matrixApi.memberAvatar(chatPage.roomId, faces[i]);
                                    var path = url !== "" ? matrixApi.roundFace(url) : "";
                                    if (url !== "" && path === "") readersWaiting += url + " ";
                                    paths.push(path !== "" ? path : "asset:///images/face.png");
                                    state += faces[i] + " " + path + " ";
                                }
                                if (state !== "") state += userIds.length;
                                if (state === readersShown) return;
                                readersShown = state;

                                if (!readersRow) {
                                    if (state === "") return;
                                    var made = readersDef.createObject();
                                    made.eventId = eventId;
                                    statusRow.add(made);
                                    readersRow = made;
                                }
                                readersRow.removeAll();
                                readersRow.visible = state !== "";
                                for (var j = 0; j < paths.length; j++) {
                                    var face = readerFaceDef.createObject();
                                    face.imageSource = paths[j];
                                    readersRow.add(face);
                                }
                                if (faces.length > 0 && userIds.length > faces.length) {
                                    var more = readerCountDef.createObject();
                                    more.text = "+" + (userIds.length - faces.length);
                                    readersRow.add(more);
                                }
                            }

                            // Always the same color for the same person
                            function nameColor(userId) {
                                var colors = chatPage.dark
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

                            function showPreview(localPath) {
                                previewPath = localPath;
                                hasPreview = true;
                            }

                            function openFile() {
                                if (fileLoading || mediaUrl === "") return;
                                var local = mediaUrl.indexOf("mxc://") === 0 ? matrixApi.localMediaUrl(mediaUrl) : mediaUrl;
                                if (local !== "") accountService.openFile(local, body);
                                else fileLoading = true; // it opens once it is here
                            }

                            property string imagePath: ""
                            property string previewPath: ""
                            property string audioPath: ""

                            function updateImage(localPath) {
                                imagePath = localPath;
                                hasImage = true;
                            }

                            // A copy that is as large as it is shown. The photo itself is for the full screen.
                            function loadPhoto() {
                                var path = matrixApi.photoPreview(mediaUrl, chatPage.contentWidth);
                                if (path !== "") updateImage(path);
                                else if (imagePath === "") imagePath = matrixApi.photoBlur(mediaUrl);
                            }

                            function pictureReady(mxc) {
                                if (mxc === mediaUrl && msgType === "m.image") loadPhoto();
                                if (readersWaiting !== "" && readersWaiting.indexOf(mxc + " ") >= 0) showReaders();
                            }

                            function setAudioPath(localPath) {
                                audioPath = localPath;
                            }

                            // Called by the page, as connecting every message to the signals
                            // is slow, and such connections stay when the page is gone
                            function mediaReady(mxc, localPath) {
                                if (faceUrl !== "" && mxc === faceUrl) facePath = localPath;
                                if (thumbUrl !== "" && mxc === thumbUrl) showPreview(localPath);
                                if (readersWaiting !== "" && readersWaiting.indexOf(mxc + " ") >= 0) showReaders();
                                if (mxc !== mediaUrl) return;
                                if (msgType === "m.image") {
                                    loadPhoto();
                                } else if (msgType === "m.audio") {
                                    setAudioPath(localPath);
                                } else if (fileLoading) {
                                    fileLoading = false;
                                    accountService.openFile(localPath, body);
                                }
                            }

                            function mediaFailed(mxc) {
                                // Not blurred for good, as if it were still loading
                                if (mxc === mediaUrl && msgType === "m.image" && !hasImage) imagePath = "";
                                if (mxc !== mediaUrl || !fileLoading) return;
                                fileLoading = false;
                                sendFailedToast.body = qsTr("The file could not be downloaded.");
                                sendFailedToast.show();
                            }

                            horizontalAlignment: HorizontalAlignment.Fill
                            leftPadding: chatPage.compact ? 8 : 16; rightPadding: chatPage.compact ? 8 : 16
                            topPadding: chatPage.nativeStyle ? (!firstInGroup ? 0 : chatPage.compact ? 4 : 8)
                                                     : (!firstInGroup ? 4 : chatPage.compact ? 10 : 16)

                            Container {
                                // In the Native style our own are on the left
                                horizontalAlignment: isOwn !== chatPage.nativeStyle ? HorizontalAlignment.Right : HorizontalAlignment.Left
                                // Cards all have the same width, bubbles are as wide as they need
                                minWidth: chatPage.nativeStyle ? chatPage.cardWidth : 0
                                maxWidth: chatPage.nativeStyle ? chatPage.cardWidth : chatPage.bubbleWidth
                                layout: DockLayout {}
                                gestureHandlers: [
                                    LongPressHandler {
                                        onLongPressed: {
                                            bubbleRoot.held = true;
                                            chatPage.pickReaction(bubbleRoot.eventId);
                                        }
                                    }
                                ]

                                // The card or bubble, stretched behind the content. Messages in a row
                                // share a card, and only the last of them has the edge. It has
                                // the color of the theme for others, and is grey for us.
                                ImageView {
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Fill
                                    imageSource: (!chatPage.nativeStyle ? (isOwn ? rootPane.art + "bubble_out" : "asset:///images/bubble_in")
                                                  : !lastInGroup ? "asset:///images/card_mid"
                                                  : isOwn ? "asset:///images/card_out" : rootPane.art + "card_in") +
                                                 (chatPage.dark ? "_dark" : "_light") + ".amd"
                                }

                                Container {
                                    horizontalAlignment: chatPage.nativeStyle ? HorizontalAlignment.Fill : HorizontalAlignment.Left
                                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                    leftPadding: chatPage.nativeStyle ? chatPage.cardPadding : 20
                                    rightPadding: chatPage.nativeStyle ? chatPage.cardPadding : 20
                                    topPadding: chatPage.nativeStyle && !firstInGroup ? 2 : chatPage.compact ? 8 : chatPage.nativeStyle ? 14 : 12
                                    // The colored edge is part of the picture behind it
                                    bottomPadding: !chatPage.nativeStyle ? (chatPage.compact ? 8 : 10)
                                                 : !lastInGroup ? 2 : chatPage.compact ? 22 : 28

                                    // Our picture is on the left, theirs on the right
                                    Container {
                                        visible: chatPage.nativeStyle && isOwn
                                        minWidth: chatPage.faceSize; maxWidth: chatPage.faceSize
                                        rightMargin: chatPage.cardPadding
                                        verticalAlignment: VerticalAlignment.Top
                                        ImageView {
                                            visible: bubbleRoot.firstInGroup
                                            imageSource: bubbleRoot.facePath !== "" ? bubbleRoot.facePath
                                                                                    : "asset:///images/default_avatar.png"
                                            preferredWidth: chatPage.faceSize; preferredHeight: chatPage.faceSize
                                            scalingMethod: ScalingMethod.AspectFill
                                        }
                                    }

                                    Container {
                                        id: bubbleParts
                                        // Negative: as wide as it needs to be
                                        layoutProperties: StackLayoutProperties { spaceQuota: chatPage.nativeStyle ? 1 : -1 }

                                        // A bubble only has the name, and only if it isn't clear who it is
                                        Label {
                                            visible: !chatPage.nativeStyle && !isOwn && firstInGroup && chatPage.showNames
                                            text: bubbleRoot.senderName
                                            textFormat: TextFormat.Plain
                                            textStyle.fontSize: FontSize.XSmall
                                            textStyle.fontWeight: FontWeight.Bold
                                            textStyle.color: Color.create(bubbleRoot.nameColor(sender))
                                            bottomMargin: 2
                                            gestureHandlers: [
                                                TapHandler { onTapped: { bubbleRoot.showPerson(); } }
                                            ]
                                        }
                                        Container {
                                            visible: chatPage.nativeStyle && firstInGroup
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                            bottomMargin: 2
                                            Label {
                                                text: bubbleRoot.senderName
                                                textFormat: TextFormat.Plain
                                                textStyle.base: rootPane.emojiStyle
                                                textStyle.fontSize: FontSize.Small
                                                textStyle.fontWeight: FontWeight.Bold
                                                textStyle.color: !isOwn && chatPage.showNames ? Color.create(bubbleRoot.nameColor(sender))
                                                                                              : chatPage.textColor
                                                verticalAlignment: VerticalAlignment.Center
                                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                                gestureHandlers: [
                                                    TapHandler { onTapped: { bubbleRoot.showPerson(); } }
                                                ]
                                            }
                                            Label {
                                                text: bubbleRoot.timeText(timestamp)
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.color: chatPage.metaColor
                                                verticalAlignment: VerticalAlignment.Center
                                                leftMargin: 12
                                            }
                                        }






                                        Container {
                                            id: quotePlace
                                            bottomMargin: bubbleRoot.quoteId !== "" ? 8 : 0
                                        }
                                        Container { id: mediaPlace }

                                        // The text. On a card it has a mark in front: how far
                                        // ours got, or a dot. Tapping it shows who has read it.
                                        Container {
                                            visible: messageText.visible || (chatPage.nativeStyle && isOwn)
                                            horizontalAlignment: chatPage.nativeStyle ? HorizontalAlignment.Fill : HorizontalAlignment.Left
                                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                            Container {
                                                visible: chatPage.nativeStyle
                                                topPadding: 10
                                                rightPadding: 10; bottomPadding: 10 // room for the finger
                                                rightMargin: 0
                                                verticalAlignment: VerticalAlignment.Top
                                                gestureHandlers: [
                                                    TapHandler { onTapped: { bubbleRoot.tickTapped(); } }
                                                ]
                                                ImageView {
                                                    imageSource: "asset:///images/" + (isOwn ? ["clock", "sent", "read", "failed"][sendStatus]
                                                                                             : "dot") + ".png"
                                                    preferredWidth: 28; preferredHeight: 28
                                                }
                                            }
                                            Container {
                                                layoutProperties: StackLayoutProperties { spaceQuota: chatPage.nativeStyle ? 1 : -1 }
                                                Label {
                                                    id: messageText
                                                    property string written: bubbleRoot.isFile || msgType === "m.image" ? body.split("\n").slice(1).join("\n") : body
                                                    property string links: rootPane.messageHtml(written, bubbleRoot.formatted)
                                                    text: links !== "" ? links : written
                                                    textFormat: links !== "" ? TextFormat.Html : TextFormat.Plain
                                                    content.flags: links !== "" ? TextContentFlag.ActiveText : TextContentFlag.Default
                                                    activeTextHandler: ActiveTextHandler {
                                                        onTriggered: { if (chatPage.openLink(event.href)) event.abort(); }
                                                    }
                                                    visible: msgType !== "m.audio" && text !== ""
                                                    multiline: true
                                                    autoSize.maxLineCount: 200
                                                    textStyle.base: rootPane.emojiStyle
                                                    textStyle.fontSize: bubbleRoot.isPing ? FontSize.XLarge : FontSize.Medium
                                                    textStyle.fontWeight: bubbleRoot.isPing ? FontWeight.Bold : FontWeight.Default
                                                    textStyle.color: bubbleRoot.isPing ? Color.create(chatPage.dark ? "#FF5C6C" : "#D01530")
                                                                   : msgType === "m.deleted" ? chatPage.metaColor : chatPage.textColor
                                                    textStyle.fontStyle: msgType === "m.deleted" ? FontStyle.Italic : FontStyle.Default
                                                }
                                            }
                                        }

                                        Label {
                                            visible: chatPage.nativeStyle && edited
                                            text: qsTr("Edited")
                                            textStyle.fontSize: FontSize.XXSmall
                                            textStyle.color: chatPage.metaColor
                                            topMargin: 0
                                        }

                                        Label {
                                            visible: warning !== ""
                                            text: warning
                                            textStyle.fontSize: FontSize.XXSmall
                                            textStyle.fontWeight: FontWeight.Bold
                                            textStyle.color: Color.create(chatPage.dark ? "#FF9A8A" : "#B3261E")
                                            topMargin: 2
                                        }

                                        // Below the text in a bubble. The faces take the place of
                                        // the ticks.
                                        Container {
                                            id: statusRow
                                            visible: !chatPage.nativeStyle
                                            horizontalAlignment: HorizontalAlignment.Right
                                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                            topMargin: 2
                                            Label {
                                                text: edited ? qsTr("Edited  %1").arg(bubbleRoot.timeText(timestamp)) : bubbleRoot.timeText(timestamp)
                                                textStyle.fontSize: FontSize.XXSmall
                                                textStyle.color: bubbleRoot.smallColor
                                                verticalAlignment: VerticalAlignment.Center
                                            }
                                            ImageView {
                                                visible: isOwn && bubbleRoot.readersShown === ""
                                                imageSource: "asset:///images/" + ["clock", "sent", "read", "failed"][sendStatus] + ".png"
                                                preferredWidth: 28; preferredHeight: 28
                                                leftMargin: 8
                                                verticalAlignment: VerticalAlignment.Center
                                            }
                                        }

                                        // Reactions and the thread are on the card, but below a bubble
                                        Container {
                                            id: reactionRows
                                        }
                                        Container {
                                            visible: chatPage.nativeStyle && bubbleRoot.threadSize > 0
                                            background: chatPage.barColor
                                            topMargin: 6
                                            leftPadding: 18; rightPadding: 18; topPadding: 10; bottomPadding: 10
                                            Label {
                                                text: bubbleRoot.threadSize === 1 ? qsTr("Thread: %1 reply").arg(bubbleRoot.threadSize) : qsTr("Thread: %1 replies").arg(bubbleRoot.threadSize)
                                                textStyle.fontSize: FontSize.XSmall
                                                textStyle.fontWeight: FontWeight.Bold
                                                textStyle.color: Color.create(rootPane.accent)
                                            }
                                            gestureHandlers: [
                                                TapHandler { onTapped: { rootPane.openThread(chatPage, bubbleRoot.eventId); } }
                                            ]
                                        }
                                    }

                                    // Only the first of theirs keeps room for it, to have more for the
                                    // text of the others. Ours all do, to line up below the name.
                                    Container {
                                        visible: chatPage.nativeStyle && !isOwn && firstInGroup
                                        minWidth: chatPage.faceSize; maxWidth: chatPage.faceSize
                                        leftMargin: chatPage.cardPadding
                                        verticalAlignment: VerticalAlignment.Top
                                        gestureHandlers: [
                                            TapHandler { onTapped: { bubbleRoot.showPerson(); } }
                                        ]
                                        ImageView {
                                            visible: bubbleRoot.firstInGroup
                                            imageSource: bubbleRoot.facePath !== "" ? bubbleRoot.facePath
                                                                                    : "asset:///images/default_avatar.png"
                                            preferredWidth: chatPage.faceSize; preferredHeight: chatPage.faceSize
                                            scalingMethod: ScalingMethod.AspectFill
                                        }
                                    }
                                }
                            }
                            Container {
                                id: reactionsBelow
                                horizontalAlignment: isOwn ? HorizontalAlignment.Right : HorizontalAlignment.Left
                            }
                            Container {
                                visible: !chatPage.nativeStyle && bubbleRoot.threadSize > 0
                                horizontalAlignment: isOwn ? HorizontalAlignment.Right : HorizontalAlignment.Left
                                background: chatPage.barColor
                                topMargin: 6
                                leftPadding: 18; rightPadding: 18; topPadding: 10; bottomPadding: 10
                                Label {
                                    text: bubbleRoot.threadSize === 1 ? qsTr("Thread: %1 reply").arg(bubbleRoot.threadSize) : qsTr("Thread: %1 replies").arg(bubbleRoot.threadSize)
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.fontWeight: FontWeight.Bold
                                    textStyle.color: Color.create(rootPane.accent)
                                }
                                gestureHandlers: [
                                    TapHandler { onTapped: { rootPane.openThread(chatPage, bubbleRoot.eventId); } }
                                ]
                            }
                        }
                    }
                ]
                
                onCreationCompleted: {
                    console.log("QML: chatPage.onCreationCompleted roomId=" + roomId);
                    
                    var usual = matrixApi.quickReactions;
                    for (var i = 0; i < usual.length; i++) {
                        var quick = quickDef.createObject();
                        quick.key = usual[i];
                        quick.place = i;
                        quickRow.add(quick);
                    }
                    owner = matrixApi.userId;
                    matrixApi.wentToBackground.connect(function() {
                        if (roomId) saveDraft();
                    });
                    matrixApi.accountClosing.connect(function() {
                        if (roomId) saveDraft();
                    });
                    matrixApi.quickReactionsChanged.connect(function() {
                        if (!roomId) return; // this page is gone
                        var keys = matrixApi.quickReactions;
                        for (var i = 0; i < quickRow.count(); i++) quickRow.at(i).key = keys[i];
                    });

                    videoPreview.finished.connect(function(id, picture) {
                        if (videoWaiting && videoWaiting.id === id) sendVideo(picture);
                    });

                    accountService.waited.connect(function(what) {
                        if (jumpingTo !== "" && what === "jump " + jumpingTo) tryJump();
                        if (settleId !== "" && what === settleId) settle();
                        if (pinId !== "" && what === pinId) checkPin();
                        if (followId !== "" && what === followId) goToEnd();
                        if (linkWaiting && what === "link " + roomId) openWaitingLink();
                        if (mentionPicked && what === "mention " + roomId) addMention();
                    });

                    matrixApi.aroundLoaded.connect(function(inRoomId, eventId, messages) {
                        if (inRoomId !== roomId || aroundId !== eventId || !loadingAround) return;
                        loadingAround = false;
                        if (messages.length === 0) {
                            sendFailedToast.body = qsTr("This message is not available.");
                            sendFailedToast.show();
                            goBack();
                            return;
                        }
                        fillingAround = true;
                        for (var i = 0; i < messages.length; i++) {
                            if (messages[i].threadRoot && messages[i].eventId !== eventId) continue;
                            if (messages[i].msgType === "m.status") placeStatus(messages[i]);
                            else placeBubble(createBubble(messages[i]));
                        }
                        fillingAround = false;
                        jumpingTo = eventId;
                        jumpTries = 0;
                        accountService.wait(400, "jump " + eventId);
                    });

                    matrixApi.typingChanged.connect(function(inRoomId) {
                        if (inRoomId === roomId) typing = matrixApi.typingText(roomId);
                    });
                    matrixApi.presenceChanged.connect(function(inRoomId) {
                        if (!roomId || threadId !== "" || aroundId !== "") return;
                        if (inRoomId === "" || inRoomId === roomId) presence = matrixApi.presenceText(roomId);
                    });

                    matrixApi.messageLoaded.connect(function(inRoomId, eventId) {
                        if (inRoomId === roomId) refreshQuotes(eventId);
                    });

                    matrixApi.threadChanged.connect(function(inRoomId, rootId) {
                        if (inRoomId !== roomId || threadId !== "") return;
                        var first = findBubble(rootId);
                        if (first && first.sender) first.threadSize = matrixApi.threadSize(rootId);
                    });

                    matrixApi.threadLoaded.connect(function(inRoomId, rootId) {
                        if (inRoomId !== roomId || threadId !== rootId) return;
                        var messages = matrixApi.threadMessages(roomId, threadId);
                        var missing = false;
                        for (var i = 0; i < messages.length; i++) {
                            if (!hasEvent(messages[i].eventId)) missing = true;
                        }
                        if (!missing) return;
                        messageContainer.removeAll();
                        lastSender = "";
                        lastTime = 0;
                        addBubbles(messages, false);
                        showFailed();
                    });

                    matrixApi.messageChanged.connect(function(inRoomId, eventId) {
                        if (inRoomId !== roomId) return;
                        refreshQuotes(eventId);
                        var bubble = findBubble(eventId);
                        if (!bubble || !bubble.sender) return;
                        var m = matrixApi.message(roomId, eventId);
                        if (!m.eventId) return;
                        bubble.formatted = m.formatted || "";
                        bubble.body = m.body;
                        bubble.edited = m.edited === 1;
                        if (m.msgType === "m.deleted") {
                            bubble.msgType = m.msgType;
                            bubble.warning = "";
                            bubble.showReactions([]);
                            if (reactTo === eventId) reactTo = "";
                            if (editing === eventId) endEdit();
                            if (replyingTo === eventId) replyingTo = "";
                            bubble.quoteId = "";
                        }
                    });

                    matrixApi.reactionsChanged.connect(function(inRoomId, eventId) {
                        if (inRoomId !== roomId) return;
                        for (var i = messageContainer.count() - 1; i >= 0; i--) {
                            var bubble = messageContainer.at(i);
                            if (bubble.eventId !== eventId) continue;
                            // Status lines can't show any
                            if (bubble.sender) bubble.showReactions(matrixApi.reactions(roomId, eventId));
                            break;
                        }
                    });

                    voiceRecorder.recordingFinished.connect(function(filePath) {
                        // Every open chat gets this signal, but only one recorded it
                        if (chatPage.voicePending) {
                            chatPage.voicePending = false;
                            var tid = "txn" + Date.now();
                            var target = chatPage.takeReply();
                            var bubble = chatPage.addOptimisticMedia(filePath, "m.audio", tid, target);
                            bubble.audioDuration = voiceRecorder.durationMs;
                            matrixApi.sendVoiceMessage(chatPage.roomId, filePath, voiceRecorder.durationMs, tid, voiceRecorder.waveform,
                                                       target.replyTo, target.threadRoot);
                        }
                    });

                    voiceRecorder.recordingFailed.connect(function(message) {
                        if (!chatPage.recording && !chatPage.voicePending) return;
                        chatPage.recording = false;
                        chatPage.voicePending = false;
                        sendFailedToast.body = message;
                        sendFailedToast.show();
                    });

                    voicePlayer.playbackFailed.connect(function(message) {
                        if (!rootPane.openChat || rootPane.openChat.roomId !== chatPage.roomId ||
                            rootPane.openChat.threadId !== chatPage.threadId) return;
                        sendFailedToast.body = message;
                        sendFailedToast.show();
                    });

                    matrixApi.messagesReceived.connect(function(inRoomId, messages) {
                        console.log("QML: messagesReceived inRoomId=" + inRoomId + " roomId=" + roomId + " isPopulated=" + isPopulated + " count=" + messages.length);
                        if (inRoomId !== roomId || isPopulated) return;
                        isPopulated = true;
                        loadingOlder = false;
                        noteOldest(messages);
                        if (unreadBefore > 0) {
                            var news = matrixApi.newInThreads(roomId, unreadBefore);
                            for (var i = 0; i < news.length; i++) noteThread(news[i].threadRoot, news[i].eventId);
                            unreadBefore = 0;
                        }
                        // Nothing may be left if the other person was blocked
                        if (messages.length === 0 && !takenAgain) {
                            showFailed();
                            return;
                        }
                        takenAgain = false;
                        messageContainer.removeAll();
                        lastSender = "";
                        lastTime = 0;
                        // The newest fill the screen. The rest follows when the user scrolls up.
                        var cut = Math.max(0, messages.length - 12);
                        chatPage.addBubbles(messages.slice(cut), false);
                        chatPage.showFailed();
                        pendingOlder = messages.slice(0, cut);
                        morePending = cut > 0;
                        matrixApi.addToLog("Timing: chat with " + messages.length + " messages, first ones after " + (Date.now() - openedAt) + " ms");
                    });

                    matrixApi.olderMessages.connect(function(inRoomId, messages, more) {
                        if (inRoomId !== roomId || !loadingOlder) return;
                        loadingOlder = false;
                        addOlder(messages);
                        noteOldest(messages);
                        moreHistory = more;
                    });
                    matrixApi.olderMessagesFailed.connect(function(inRoomId, message) {
                        if (inRoomId !== roomId || !loadingOlder) return;
                        loadingOlder = false;
                        sendFailedToast.body = message;
                        sendFailedToast.show();
                    });
                    matrixApi.historyReset.connect(function(inRoomId) {
                        if (inRoomId !== roomId || threadId !== "" || aroundId !== "") return;
                        isPopulated = false; // take the messages again, all of them
                        takenAgain = true;
                        pendingOlder = [];
                        morePending = false;
                        openedAt = Date.now();
                        matrixApi.fetchMessages(roomId);
                    });

                    matrixApi.newMessages.connect(function(inRoomId, messages) {
                        console.log("QML: newMessages inRoomId=" + inRoomId + " count=" + messages.length);
                        if (inRoomId !== roomId) return;
                        chatPage.addBubbles(messages, true);
                        if (threadId !== "" || aroundId !== "") return;
                        for (var i = 0; i < messages.length; i++) {
                            var rootId = messages[i].threadRoot || "";
                            if (rootId === "") continue;
                            var first = findBubble(rootId);
                            if (first && first.sender) first.threadSize = matrixApi.threadSize(rootId);
                            // Not if it is ours, or if that thread is open on top of this page
                            if (messages[i].sender === matrixApi.userId ||
                                (rootPane.openChat && rootPane.openChat.threadId === rootId)) continue;
                            noteThread(rootId, messages[i].eventId);
                        }
                    });

                    // Swap locked bubbles for the real messages, in place
                    matrixApi.messagesDecrypted.connect(function(inRoomId, messages) {
                        if (inRoomId !== roomId) return;
                        for (var i = 0; i < messages.length; i++) {
                            for (var j = messageContainer.count() - 1; j >= 0; j--) {
                                if (messageContainer.at(j).eventId !== messages[i].eventId) continue;
                                if (messages[i].body === "") {
                                    messageContainer.remove(messageContainer.at(j));
                                    joinCards();
                                } else {
                                    var unlocked = chatPage.createBubble(messages[i]);
                                    unlocked.firstInGroup = messageContainer.at(j).firstInGroup;
                                    unlocked.lastInGroup = messageContainer.at(j).lastInGroup;
                                    messageContainer.replace(j, unlocked);
                                }
                                break;
                            }
                            refreshQuotes(messages[i].eventId);
                        }
                    });
                    
                    matrixApi.messageSent.connect(function(inRoomId, txnId, eventId) {
                        if (inRoomId !== roomId) return;
                        for (var i = 0; i < messageContainer.count(); i++) {
                            var bubble = messageContainer.at(i);
                            if (bubble.txnId === txnId) {
                                // In case the sync added it as a new one already
                                for (var j = messageContainer.count() - 1; j > i; j--) {
                                    if (messageContainer.at(j).eventId === eventId)
                                        messageContainer.remove(messageContainer.at(j));
                                }
                                bubble.eventId = eventId;
                                bubble.formatted = matrixApi.message(roomId, eventId).formatted || "";
                                bubble.sendStatus = 1; // Sent
                                bubble.showReaders();
                                joinCards();
                                return;
                            }
                        }
                        // It was sent from the page of a thread, on top of this one
                        var m = matrixApi.message(roomId, eventId);
                        if (m.eventId) addBubbles([m], true);
                    });

                    matrixApi.memberNameChanged.connect(function(inRoomId, userId) {
                        if (inRoomId !== roomId) return;
                        for (var i = 0; i < messageContainer.count(); i++) {
                            var bubble = messageContainer.at(i);
                            if (bubble.sender === userId) bubble.showSender();
                            if (bubble.sender && bubble.readersShown.indexOf(userId + " ") >= 0) bubble.showReaders();
                        }
                        refreshQuotes("");
                        typing = matrixApi.typingText(roomId);
                    });

                    matrixApi.roomEncryptionChanged.connect(function(inRoomId) {
                        if (inRoomId !== roomId) return;
                        encryption = matrixApi.roomEncryption(roomId);
                        refreshWarnings();
                    });
                    matrixApi.messageWarningsChanged.connect(function() { refreshWarnings(); });
                    matrixApi.keyNotesChanged.connect(function() {
                        if (roomId) showKeyNote();
                    });
                    matrixApi.pinsChanged.connect(function(inRoomId) {
                        if (inRoomId === roomId && threadId === "" && aroundId === "")
                            pinCount = matrixApi.pinnedCount(roomId);
                    });
                    matrixApi.mentionsLoaded.connect(function(inRoomId) {
                        if (inRoomId === roomId && mentionAt >= 0) findMentions();
                    });
                    matrixApi.roomReplaced.connect(function(inRoomId) {
                        if (inRoomId === roomId && threadId === "" && aroundId === "") showReplaced();
                    });

                    accountService.waited.connect(function(what) {
                        if (what.indexOf("unsent ") === 0) removeUnsent(what.substring(7));
                    });
                    matrixApi.messageFailed.connect(function(inRoomId, txnId, message) {
                        if (inRoomId !== roomId) return;
                        for (var i = 0; i < messageContainer.count(); i++) {
                            var bubble = messageContainer.at(i);
                            if (bubble.txnId === txnId) {
                                bubble.sendStatus = 3; // Failed
                                break;
                            }
                        }
                        sendFailedToast.body = message;
                        sendFailedToast.show();
                    });

                    matrixApi.receiptReceived.connect(function(inRoomId, eventId, userId) {
                        if (inRoomId !== roomId || userId === matrixApi.userId) return;
                        
                        var found = false;
                        for (var i = messageContainer.count() - 1; i >= 0; i--) {
                            var bubble = messageContainer.at(i);
                            if (bubble.eventId === eventId) found = true;
                            if (found && bubble.isOwn) {
                                bubble.sendStatus = 2; // Read
                            }
                        }
                    });
                    
                    matrixApi.readersChanged.connect(function(inRoomId) {
                        if (inRoomId !== roomId) return;
                        for (var i = messageContainer.count() - 1; i >= 0; i--) {
                            var bubble = messageContainer.at(i);
                            if (bubble.sender) bubble.showReaders();
                        }
                    });

                    rootPane.matrixApiMediaDownloaded.connect(function(mxc, localPath) {
                        if (avatarUrl === mxc) avatarPath = localPath;
                        if (!roomId) return; // this page is gone
                        for (var i = 0; i < messageContainer.count(); i++) {
                            var bubble = messageContainer.at(i);
                            if (bubble.sender) bubble.mediaReady(mxc, localPath);
                        }
                    });
                    matrixApi.pictureReady.connect(function(mxc) {
                        if (!roomId) return;
                        for (var i = 0; i < messageContainer.count(); i++) {
                            var bubble = messageContainer.at(i);
                            if (bubble.sender) bubble.pictureReady(mxc);
                        }
                    });
                    matrixApi.mediaFailed.connect(function(mxc) {
                        if (!roomId) return;
                        for (var i = 0; i < messageContainer.count(); i++) {
                            var bubble = messageContainer.at(i);
                            if (bubble.sender) bubble.mediaFailed(mxc);
                        }
                    });

                    matrixApi.roomNameUpdated.connect(function(inRoomId, name) {
                        if (inRoomId === roomId) {
                            roomName = name;
                        }
                    });

                    matrixApi.avatarUpdated.connect(function(inRoomId, url) {
                        if (inRoomId === roomId) {
                            avatarUrl = url;
                        }
                    });
                }
                
                Container {
                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    background: rootPane.wall

                    attachedObjects: [
                        LayoutUpdateHandler {
                            onLayoutFrameChanged: {
                                if (layoutFrame.width > 0) chatPage.paneWidth = layoutFrame.width;
                            }
                        }
                    ]

                    Container {
                        layout: DockLayout {}
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        horizontalAlignment: HorizontalAlignment.Fill

                        ImageView {
                            visible: chatBackground.photo !== ""
                            imageSource: chatBackground.photo
                            scalingMethod: ScalingMethod.AspectFill
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill
                        }
                        Container {
                            visible: chatBackground.photo !== ""
                            background: rootPane.wall
                            opacity: rootPane.photoDimming
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill
                        }

                        ScrollView {
                            id: chatScrollView
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill
                            scrollViewProperties.scrollMode: ScrollMode.Vertical
                            // The user is in charge as soon as they touch it
                            onTouch: { if (event.isDown() || event.isMove()) chatPage.unpin(); }
                            onViewableAreaChanged: { chatPage.noteMoved(); }

                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                ActivityIndicator {
                                    visible: chatPage.loadingAround
                                    running: chatPage.loadingAround
                                    preferredWidth: 100; preferredHeight: 100
                                    horizontalAlignment: HorizontalAlignment.Center
                                }
                                Button {
                                    visible: chatPage.moreHistory && !chatPage.morePending
                                    enabled: !chatPage.loadingOlder
                                    text: chatPage.loadingOlder ? qsTr("Loading...") : qsTr("Load older messages")
                                    horizontalAlignment: HorizontalAlignment.Center
                                    topMargin: 20
                                    onClicked: { chatPage.loadOlder(); }
                                }
                                Container {
                                    id: messageContainer
                                    objectName: "messageContainer"
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    bottomPadding: 20
                                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                                    attachedObjects: [
                                        LayoutUpdateHandler {
                                            id: messagesPlace
                                            onLayoutFrameChanged: {
                                                var grown = layoutFrame.height - chatPage.messagesHeight;
                                                chatPage.messagesHeight = layoutFrame.height;
                                                if (grown <= 0) return;
                                                if (chatPage.following) {
                                                    chatPage.goToEnd();
                                                } else if (chatPage.pinned) {
                                                    chatPage.keepPlace = false;
                                                    chatScrollView.scrollToPoint(0, 999999, ScrollAnimation.None);
                                                } else if (chatPage.keepPlace) {
                                                    chatPage.keepPlace = false;
                                                    chatPage.startSettling();
                                                }
                                            }
                                        }
                                    ]
                                }
                            }
                        }
                    }

                    // Something about keys. It stays until it was tapped and read.
                    Container {
                        visible: chatPage.keyNoteKind !== "" && chatPage.reactTo === ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: Color.create(chatPage.dark ? "#FF9A8A" : "#B3261E")
                        leftPadding: 8
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            background: chatPage.barColor
                            topPadding: 8; bottomPadding: 8; leftPadding: 16; rightPadding: 16
                            Label {
                                text: chatPage.keyNoteTitle
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.fontSize: FontSize.Small
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: Color.create(chatPage.dark ? "#FF9A8A" : "#B3261E")
                                bottomMargin: 0
                            }
                            Label {
                                text: qsTr("Tap to read what this means")
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: chatPage.textColor
                                topMargin: 0
                            }
                        }
                        gestureHandlers: [
                            TapHandler {
                                onTapped: {
                                    keyNoteDialog.roomId = chatPage.roomId;
                                    keyNoteDialog.kind = chatPage.keyNoteKind;
                                    keyNoteDialog.title = chatPage.keyNoteTitle;
                                    keyNoteDialog.body = chatPage.keyNoteText;
                                    keyNoteDialog.show();
                                }
                            }
                        ]
                    }

                    // The room was replaced
                    Container {
                        visible: chatPage.replaced && chatPage.reactTo === ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: Color.create(rootPane.accent)
                        leftPadding: 8
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            background: chatPage.barColor
                            topPadding: 8; bottomPadding: 8; leftPadding: 16; rightPadding: 16
                            Label {
                                text: qsTr("This room was replaced by a newer one")
                                textStyle.fontSize: FontSize.Small
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: Color.create(rootPane.accent)
                                bottomMargin: 0
                            }
                            Label {
                                text: chatPage.newRoomId !== "" ? qsTr("Tap here to go to the new room") : qsTr("It doesn't say where the new room is")
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: chatPage.textColor
                                topMargin: 0
                            }
                        }
                        gestureHandlers: [
                            TapHandler { onTapped: { chatPage.openNewRoom(); } }
                        ]
                    }

                    // Something new in a thread
                    Container {
                        visible: chatPage.threadNews.length > 0 && chatPage.reactTo === ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: Color.create(rootPane.accent)
                        leftPadding: 8
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            background: chatPage.barColor
                            topPadding: 8; bottomPadding: 8; leftPadding: 16; rightPadding: 16
                            Label {
                                text: chatPage.threadNews.length > 1 ? qsTr("New in %1 threads").arg(chatPage.threadNews.length) : qsTr("New in thread")
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: Color.create(rootPane.accent)
                                bottomMargin: 0
                            }
                            Label {
                                text: chatPage.threadNewsText
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.fontSize: FontSize.Small
                                textStyle.color: chatPage.textColor
                                topMargin: 0
                            }
                        }
                        gestureHandlers: [
                            TapHandler {
                                onTapped: {
                                    var news = chatPage.threadNews;
                                    if (news.length > 0) rootPane.openThread(chatPage, news[news.length - 1].root);
                                }
                            }
                        ]
                    }

                    // Reaction picker
                    Container {
                        visible: chatPage.reactTo !== ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.barColor
                        topPadding: 8; bottomPadding: 8; leftPadding: 10; rightPadding: 10
                        Container {
                            id: quickRow
                            horizontalAlignment: HorizontalAlignment.Center
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        }
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Button {
                                visible: chatPage.aroundId === ""
                                text: qsTr("Reply")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    var eventId = chatPage.reactTo;
                                    chatPage.reactTo = "";
                                    chatPage.startReply(eventId);
                                }
                            }
                            Button {
                                visible: chatPage.threadId === ""
                                text: qsTr("Thread")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    var bubble = chatPage.findBubble(chatPage.reactTo);
                                    var rootId = bubble && bubble.threadRoot !== "" ? bubble.threadRoot : chatPage.reactTo;
                                    chatPage.reactTo = "";
                                    rootPane.openThread(chatPage, rootId);
                                }
                            }
                        }
                        Container {
                            visible: !chatPage.reactOwn
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Button {
                                text: qsTr("Report")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    var eventId = chatPage.reactTo;
                                    chatPage.reactTo = "";
                                    reportPrompt.ask(chatPage.roomId, eventId);
                                }
                            }
                            Button {
                                text: qsTr("Profile")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    var bubble = chatPage.findBubble(chatPage.reactTo);
                                    chatPage.reactTo = "";
                                    if (bubble) personPage.show(chatPage.roomId, bubble.sender, "");
                                }
                            }
                        }
                        Container {
                            visible: chatPage.reactOwn
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Button {
                                visible: chatPage.reactText && chatPage.aroundId === ""
                                text: qsTr("Edit")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    var eventId = chatPage.reactTo;
                                    chatPage.reactTo = "";
                                    chatPage.startEdit(eventId);
                                }
                            }
                            Button {
                                text: qsTr("Delete")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    deleteDialog.roomId = chatPage.roomId;
                                    deleteDialog.eventId = chatPage.reactTo;
                                    chatPage.reactTo = "";
                                    deleteDialog.show();
                                }
                            }
                        }
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Button {
                                text: qsTr("More")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    emojiGrid.start();
                                    emojiSheet.open();
                                }
                            }
                            Button {
                                text: chatPage.reactPinned ? qsTr("Unpin") : qsTr("Pin")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: {
                                    matrixApi.setPinned(chatPage.roomId, chatPage.reactTo, !chatPage.reactPinned);
                                    chatPage.reactTo = "";
                                }
                            }
                            Button {
                                text: qsTr("Cancel")
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: { chatPage.reactTo = ""; }
                            }
                        }
                    }

                    // The player needs a place on screen while its picture is taken
                    Container {
                        visible: chatPage.preparingVideo
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.barColor
                        topPadding: 8; bottomPadding: 8; leftPadding: 24; rightPadding: 24
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        ForeignWindowControl {
                            id: previewWindow
                            preferredWidth: 192; preferredHeight: 108
                            verticalAlignment: VerticalAlignment.Center
                        }
                        Label {
                            text: qsTr("Preparing video...")
                            textStyle.color: chatPage.metaColor
                            leftMargin: 24
                            verticalAlignment: VerticalAlignment.Center
                        }
                    }

                    // What the paper clip offers
                    Container {
                        visible: chatPage.attaching && !chatPage.recording
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.barColor
                        topPadding: 8; bottomPadding: 8; leftPadding: 10; rightPadding: 10
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Button {
                            text: qsTr("Photo")
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                chatPage.attaching = false;
                                imagePicker.open();
                            }
                        }
                        Button {
                            text: qsTr("Video")
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                chatPage.attaching = false;
                                videoPicker.open();
                            }
                        }
                        Button {
                            text: qsTr("File")
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                chatPage.attaching = false;
                                anyFilePicker.open();
                            }
                        }
                        Button {
                            text: "PING!!!"
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: {
                                chatPage.attaching = false;
                                chatPage.sendPing();
                            }
                        }
                    }

                    // Reply bar
                    Container {
                        visible: chatPage.replyingTo !== ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.barColor
                        topPadding: 8; leftPadding: 24; rightPadding: 16
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Container {
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            Label {
                                text: qsTr("Replying to %1").arg(chatPage.replyName)
                                textFormat: TextFormat.Plain
                                textStyle.fontSize: FontSize.Small
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: Color.create(rootPane.accent)
                                bottomMargin: 0
                            }
                            Label {
                                text: chatPage.replyText
                                textFormat: TextFormat.Plain
                                textStyle.base: rootPane.emojiStyle
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: chatPage.metaColor
                                topMargin: 0
                            }
                        }
                        Button {
                            text: qsTr("Cancel")
                            preferredWidth: 220
                            verticalAlignment: VerticalAlignment.Center
                            onClicked: { chatPage.replyingTo = ""; }
                        }
                    }

                    // The chosen file, before it is sent
                    Container {
                        visible: chatPage.heldPath !== "" && chatPage.editing === "" && !chatPage.recording
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.barColor
                        topPadding: 8; bottomPadding: 8; leftPadding: 24; rightPadding: 16
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        ImageView {
                            id: heldPicture
                            property bool isPhoto: chatPage.heldPath !== "" && chatPage.heldKind === "m.image"
                            property string url: (chatPage.heldPath.indexOf("/") === 0 ? "file://" : "") + chatPage.heldPath
                            imageSource: isPhoto ? url : "asset:///images/file.png"
                            scalingMethod: isPhoto ? ScalingMethod.AspectFill : ScalingMethod.AspectFit
                            preferredWidth: isPhoto ? (chatPage.compact ? 140 : 200) : 72
                            preferredHeight: isPhoto ? (chatPage.compact ? 140 : 200) : 72
                            verticalAlignment: VerticalAlignment.Center
                            gestureHandlers: [
                                TapHandler {
                                    onTapped: {
                                        if (heldPicture.isPhoto) chatPage.showFullImage(heldPicture.url, "");
                                    }
                                }
                            ]
                        }
                        Container {
                            leftMargin: 20
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            Label {
                                text: chatPage.heldPhotos.length > 1 ? qsTr("%1 photos").arg(chatPage.heldPhotos.length)
                                    : chatPage.heldPath.substring(chatPage.heldPath.lastIndexOf("/") + 1)
                                textFormat: TextFormat.Plain
                                textStyle.fontSize: FontSize.Small
                                textStyle.color: chatPage.textColor
                                bottomMargin: 0
                            }
                            Label {
                                text: chatPage.heldPhotos.length > 1 ? qsTr("Not sent yet. A caption goes with the first.") : qsTr("Not sent yet")
                                multiline: true
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: chatPage.metaColor
                                topMargin: 0
                            }
                        }
                        Button {
                            text: qsTr("Cancel")
                            preferredWidth: 220
                            verticalAlignment: VerticalAlignment.Center
                            onClicked: { chatPage.heldPath = ""; }
                        }
                    }

                    // Editing bar
                    Container {
                        visible: chatPage.editing !== ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.barColor
                        topPadding: 8; leftPadding: 24; rightPadding: 16
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Label {
                            text: qsTr("Editing message")
                            textStyle.color: chatPage.metaColor
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        }
                        Button {
                            text: qsTr("Cancel")
                            preferredWidth: 220
                            onClicked: { chatPage.endEdit(); }
                        }
                    }

                    // Recording bar
                    Container {
                        visible: chatPage.recording
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.inputColor
                        topPadding: 12; bottomPadding: 12; leftPadding: 24; rightPadding: 16
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Label {
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            verticalAlignment: VerticalAlignment.Center
                            text: qsTr("Recording  %1").arg(Math.floor(voiceRecorder.durationMs / 60000) + ":" + (Math.floor(voiceRecorder.durationMs / 1000) % 60 < 10 ? "0" : "") + Math.floor(voiceRecorder.durationMs / 1000) % 60)
                            textStyle.color: Color.create("#FF7A7E")
                        }
                        Button {
                            text: qsTr("Cancel")
                            preferredWidth: 220
                            onClicked: {
                                chatPage.recording = false;
                                voiceRecorder.cancel();
                            }
                        }
                        ImageButton {
                            defaultImageSource: rootPane.art + "btn_send.png"
                            preferredWidth: 88; preferredHeight: 88
                            leftMargin: 16
                            verticalAlignment: VerticalAlignment.Center
                            onClicked: { chatPage.sendRecording(); }
                        }
                    }

                    // Who can be mentioned
                    Container {
                        id: mentionRows
                        visible: chatPage.mentionShown !== "" && !chatPage.recording
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.barColor
                    }

                    // Message box
                    Container {
                        // The reaction picker needs its place on a small screen
                        visible: !chatPage.recording && chatPage.aroundId === "" &&
                                 !(chatPage.compact && chatPage.reactTo !== "")
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.inputColor
                        topPadding: chatPage.compact ? 4 : 12; bottomPadding: chatPage.compact ? 4 : 12
                        leftPadding: chatPage.compact ? 8 : 16; rightPadding: chatPage.compact ? 8 : 16
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

                        // The icons are square; the padding centers them on the 88 high send button
                        Container {
                            verticalAlignment: VerticalAlignment.Bottom
                            bottomPadding: 8
                            rightMargin: 0
                            ImageButton {
                                defaultImageSource: "asset:///images/btn_attach.png"
                                preferredWidth: 72; preferredHeight: 72
                                onClicked: {
                                    chatPage.emojiOpen = false;
                                    chatPage.attaching = !chatPage.attaching;
                                }
                            }
                        }
                        Container {
                            visible: !chatPage.nativeStyle
                            verticalAlignment: VerticalAlignment.Bottom
                            bottomPadding: 8
                            leftMargin: 0
                            ImageButton {
                                defaultImageSource: "asset:///images/btn_emoji.png"
                                preferredWidth: 72; preferredHeight: 72
                                onClicked: { chatPage.toggleEmoji(); }
                            }
                        }
                        // In the Native style it is white in the dark theme too
                        Container {
                            id: messageBox
                            property bool white: chatPage.nativeStyle && chatPage.dark
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            verticalAlignment: VerticalAlignment.Center
                            background: white ? Color.White : Color.Transparent
                            TextArea {
                                id: messageField
                                backgroundVisible: !messageBox.white
                                textStyle.color: messageBox.white ? Color.create("#17191C") : chatPage.textColor
                                hintText: chatPage.heldPath !== "" && chatPage.editing === ""
                                          ? (chatPage.encryption === "plain" ? qsTr("Add a caption (unencrypted)") : qsTr("Add a caption"))
                                        : chatPage.encryption === "encrypted" ? qsTr("Send an encrypted message")
                                        : chatPage.encryption === "plain" ? qsTr("Send an unencrypted message")
                                        : qsTr("Send a message")
                                horizontalAlignment: HorizontalAlignment.Fill
                                maxHeight: 260
                                textStyle.base: rootPane.emojiStyle
                                editor {
                                    onCursorPositionChanged: {
                                        if (!messageField.focused) return;
                                        chatPage.typedAt = messageField.editor.cursorPosition;
                                        chatPage.findMentions();
                                    }
                                }
                                input {
                                    // With Default, Enter makes a line break and submitted() is not emitted
                                    submitKey: matrixApi.enterSends ? SubmitKey.Send : SubmitKey.Default
                                    onSubmitted: { if (matrixApi.enterSends) chatPage.sendDraft(); }
                                }
                                // The text property lags behind while typing, so track both signals
                                onTextChanging: {
                                    chatPage.draft = text;
                                    if (text !== "" && text !== chatPage.draftShown) matrixApi.noteTyping(chatPage.roomId);
                                    chatPage.findMentions();
                                }
                                onTextChanged: { chatPage.draft = text; }
                                onFocusedChanged: {
                                    // The phone's own keyboard takes the place of the emoji
                                    if (focused && !hasKeys) chatPage.emojiOpen = false;
                                }
                            }
                        }
                        Container {
                            visible: chatPage.nativeStyle
                            verticalAlignment: VerticalAlignment.Bottom
                            bottomPadding: 8
                            leftMargin: 8
                            ImageButton {
                                defaultImageSource: "asset:///images/btn_smiley.png"
                                preferredWidth: 72; preferredHeight: 72
                                onClicked: { chatPage.toggleEmoji(); }
                            }
                        }
                        ImageButton {
                            defaultImageSource: rootPane.art + "btn_send.png"
                            preferredWidth: 88; preferredHeight: 88
                            leftMargin: 16
                            verticalAlignment: VerticalAlignment.Bottom
                            visible: chatPage.draft.length > 0 || chatPage.heldPath !== ""
                            onClicked: {
                                chatPage.sendDraft();
                                // The tap took the focus. Give it back. After an edit, what was
                                // typed before it is in the box again.
                                chatPage.goOnWriting();
                            }
                        }
                        // With nothing typed, the same spot records a voice note
                        ImageButton {
                            defaultImageSource: rootPane.art + "btn_mic.png"
                            preferredWidth: 88; preferredHeight: 88
                            leftMargin: 16
                            verticalAlignment: VerticalAlignment.Bottom
                            visible: chatPage.draft.length === 0 && chatPage.heldPath === ""
                            onClicked: { chatPage.startRecording(); }
                        }
                    }
                    Container {
                        id: emojiPlace
                        visible: chatPage.emojiOpen && chatPage.reactTo === "" && !chatPage.recording && chatPage.aroundId === ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: chatPage.inputColor
                    }
                }
            }
        }
    ]
}
