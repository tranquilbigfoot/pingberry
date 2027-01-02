import bb.cascades 1.0

// All emoji, by group
Container {
    id: emojiGrid
    property variant emojiBase      // the style with the font for them
    property string pressed: "#33888888"
    property string font            // see chatBackground.emojiFont
    onFontChanged: { fill(); }
    signal picked(string key)

    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
    horizontalAlignment: HorizontalAlignment.Fill

    // Call it before showing the grid. It is only filled then, as that takes a moment.
    function start() {
        if (gridGroup.selectedIndex < 0) gridGroup.selectedIndex = 0;
    }

    function fill() {
        if (!gridGroup.selectedValue) return;
        var keys = emoji.group(gridGroup.selectedValue, font);
        gridModel.clear();
        for (var i = 0; i < keys.length; i++) gridModel.append({ key: keys[i], shown: emoji.joined(keys[i]), picture: emoji.picture(keys[i]) });
    }

    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        leftPadding: 20; rightPadding: 20; topPadding: 16; bottomPadding: 16
        DropDown {
            id: gridGroup
            title: qsTr("Group")
            horizontalAlignment: HorizontalAlignment.Fill
            Option { text: qsTr("Smileys"); value: "Smileys & Emotion" }
            Option { text: qsTr("People"); value: "People & Body" }
            Option { text: qsTr("Animals and nature"); value: "Animals & Nature" }
            Option { text: qsTr("Food and drink"); value: "Food & Drink" }
            Option { text: qsTr("Travel and places"); value: "Travel & Places" }
            Option { text: qsTr("Activities"); value: "Activities" }
            Option { text: qsTr("Objects"); value: "Objects" }
            Option { text: qsTr("Symbols"); value: "Symbols" }
            Option { text: qsTr("Flags"); value: "Flags" }
            onSelectedValueChanged: { emojiGrid.fill(); }
        }
    }
    ListView {
        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
        layout: GridListLayout { columnCount: 6 }
        dataModel: ArrayDataModel { id: gridModel }
        // Items can only reach their list
        property variant emojiBase: emojiGrid.emojiBase
        property string pressed: emojiGrid.pressed
        onTriggered: { emojiGrid.picked(gridModel.data(indexPath).key); }
        listItemComponents: [
            ListItemComponent {
                type: ""
                Container {
                    id: emojiCell
                    layout: DockLayout {}
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    background: ListItem.active ? Color.create(emojiCell.ListItem.view.pressed) : Color.Transparent
                    ImageView {
                        visible: ListItemData.picture !== ""
                        imageSource: ListItemData.picture
                        preferredWidth: 48; preferredHeight: 48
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
                        textStyle.base: emojiCell.ListItem.view.emojiBase
                        textStyle.fontSize: FontSize.XLarge
                    }
                }
            }
        ]
    }
}
