import bb.cascades 1.0

// Emoji below the message box, like the phone's own page for symbols: three rows that
// scroll sideways, and the groups below them
Container {
    id: emojiPanel
    property variant emojiBase      // the style with the font for them
    property string pressed: "#33888888"
    property real cell: 72          // the size of one emoji
    property string font            // see chatBackground.emojiFont
    onFontChanged: { fill(); }
    property int group: -1
    signal picked(string key)

    property variant groups: [
        { name: "Smileys & Emotion", key: "\uD83D\uDE00" },
        { name: "People & Body", key: "\uD83D\uDC4B" },
        { name: "Animals & Nature", key: "\uD83D\uDC3B" },
        { name: "Food & Drink", key: "\uD83C\uDF54" },
        { name: "Travel & Places", key: "\uD83D\uDE97" },
        { name: "Activities", key: "\u26BD" },
        { name: "Objects", key: "\uD83D\uDCA1" },
        { name: "Symbols", key: "\uD83D\uDD23" },
        { name: "Flags", key: "\uD83C\uDFC1" }
    ]

    function showGroup(place) {
        if (place === group) return;
        group = place;
        fill();
    }

    function fill() {
        if (group < 0) return;
        var keys = emoji.group(groups[group].name, font);
        panelModel.clear();
        for (var i = 0; i < keys.length; i++) panelModel.append({ key: keys[i], shown: emoji.joined(keys[i]), picture: emoji.picture(keys[i]) });
    }

    horizontalAlignment: HorizontalAlignment.Fill

    onCreationCompleted: {
        for (var i = 0; i < groups.length; i++) {
            var item = groupDef.createObject();
            item.place = i;
            item.key = groups[i].key;
            groupRow.add(item);
        }
        showGroup(0);
    }

    attachedObjects: [
        ComponentDefinition {
            id: groupDef
            Container {
                id: groupItem
                property int place: 0
                property string key: ""
                layout: DockLayout {}
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                preferredHeight: emojiPanel.cell
                leftMargin: 0; rightMargin: 0
                background: emojiPanel.group === place ? Color.create(emojiPanel.pressed) : Color.Transparent
                Label {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    text: groupItem.key
                    textFormat: TextFormat.Plain
                    textStyle.base: emojiPanel.emojiBase
                    textStyle.fontSize: FontSize.Medium
                }
                gestureHandlers: [
                    TapHandler { onTapped: { emojiPanel.showGroup(groupItem.place); } }
                ]
            }
        }
    ]

    ListView {
        horizontalAlignment: HorizontalAlignment.Fill
        preferredHeight: emojiPanel.cell * 3
        maxHeight: emojiPanel.cell * 3
        layout: GridListLayout {
            orientation: LayoutOrientation.LeftToRight
            columnCount: 3 // rows, as it goes sideways
            horizontalCellSpacing: 0
            verticalCellSpacing: 0
        }
        dataModel: ArrayDataModel { id: panelModel }
        // Items can only reach their list
        property variant emojiBase: emojiPanel.emojiBase
        property string pressed: emojiPanel.pressed
        onTriggered: { emojiPanel.picked(panelModel.data(indexPath).key); }
        listItemComponents: [
            ListItemComponent {
                type: ""
                Container {
                    id: panelCell
                    layout: DockLayout {}
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    background: ListItem.active ? Color.create(panelCell.ListItem.view.pressed) : Color.Transparent
                    ImageView {
                        visible: ListItemData.picture !== ""
                        imageSource: ListItemData.picture
                        preferredWidth: 42; preferredHeight: 42
                        scalingMethod: ScalingMethod.AspectFit
                        loadEffect: ImageViewLoadEffect.None
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                    }
                    Label {
                        visible: ListItemData.picture === ""
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        text: ListItemData.shown
                        textFormat: TextFormat.Plain
                        content.flags: TextContentFlag.EmoticonsOff
                        textStyle.base: panelCell.ListItem.view.emojiBase
                        textStyle.fontSize: FontSize.Large
                    }
                }
            }
        ]
    }
    Divider { topMargin: 0; bottomMargin: 0 }
    Container {
        id: groupRow
        horizontalAlignment: HorizontalAlignment.Fill
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        topMargin: 0
    }
}
