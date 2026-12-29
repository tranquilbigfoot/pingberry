import bb.cascades 1.0

// A message for the page of the chat theme. It has the sizes, colors and pictures of a real
// one, so change it together with bubbleDef in main.qml.
Container {
    id: preview
    property bool isOwn: false
    property string name: ""
    property string facePath: ""
    property string text: ""
    property string time: ""
    property bool nativeStyle: true
    property bool dark: false
    property bool compact: false
    property string art: "asset:///images/themes/blue/" // the folder with the images of the theme
    property real paneWidth: 720
    property variant emojiBase
    property variant ownMetaColor

    property variant textColor: dark ? Color.create("#F1F3F5") : Color.create("#17191C")
    property variant metaColor: dark ? Color.create("#A3ADB8") : Color.create(nativeStyle ? "#56606A" : "#66707B")
    property real faceSize: compact ? 64 : 84
    property real cardPadding: compact ? 12 : 16
    property real cardWidth: paneWidth - (compact ? 40 : 64)

    horizontalAlignment: HorizontalAlignment.Fill
    leftPadding: compact ? 8 : 16; rightPadding: compact ? 8 : 16
    topPadding: nativeStyle ? (compact ? 4 : 8) : (compact ? 10 : 16)

    Container {
        horizontalAlignment: isOwn !== nativeStyle ? HorizontalAlignment.Right : HorizontalAlignment.Left
        minWidth: nativeStyle ? cardWidth : 0
        maxWidth: nativeStyle ? cardWidth : paneWidth * 0.8
        layout: DockLayout {}

        ImageView {
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            imageSource: (!nativeStyle ? (isOwn ? art + "bubble_out" : "asset:///images/bubble_in")
                          : isOwn ? "asset:///images/card_out" : art + "card_in") + (dark ? "_dark" : "_light") + ".amd"
        }

        Container {
            horizontalAlignment: nativeStyle ? HorizontalAlignment.Fill : HorizontalAlignment.Left
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            leftPadding: nativeStyle ? cardPadding : 20
            rightPadding: nativeStyle ? cardPadding : 20
            topPadding: compact ? 8 : nativeStyle ? 14 : 12
            bottomPadding: !nativeStyle ? (compact ? 8 : 10) : compact ? 22 : 28

            // Our picture is on the left, theirs on the right
            ImageView {
                visible: nativeStyle && isOwn
                imageSource: facePath !== "" ? facePath : "asset:///images/default_avatar.png"
                preferredWidth: faceSize; preferredHeight: faceSize
                minWidth: faceSize; maxWidth: faceSize
                rightMargin: cardPadding
                scalingMethod: ScalingMethod.AspectFill
                verticalAlignment: VerticalAlignment.Top
            }

            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: nativeStyle ? 1 : -1 }

                Container {
                    visible: nativeStyle
                    horizontalAlignment: HorizontalAlignment.Fill
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    bottomMargin: 2
                    Label {
                        text: preview.name
                        textFormat: TextFormat.Plain
                        textStyle.base: preview.emojiBase
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.Bold
                        textStyle.color: textColor
                        verticalAlignment: VerticalAlignment.Center
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                    }
                    Label {
                        text: preview.time
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: metaColor
                        verticalAlignment: VerticalAlignment.Center
                        leftMargin: 12
                    }
                }

                Container {
                    horizontalAlignment: nativeStyle ? HorizontalAlignment.Fill : HorizontalAlignment.Left
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    Container {
                        visible: nativeStyle
                        topPadding: 10
                        rightMargin: 10
                        verticalAlignment: VerticalAlignment.Top
                        ImageView {
                            imageSource: isOwn ? "asset:///images/read.png" : "asset:///images/dot.png"
                            preferredWidth: 28; preferredHeight: 28
                        }
                    }
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: nativeStyle ? 1 : -1 }
                        Label {
                            text: preview.text
                            textFormat: TextFormat.Plain
                            multiline: true
                            textStyle.base: preview.emojiBase
                            textStyle.fontSize: FontSize.Medium
                            textStyle.color: textColor
                        }
                    }
                }

                // Below the text in a bubble
                Container {
                    visible: !nativeStyle
                    horizontalAlignment: HorizontalAlignment.Right
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    topMargin: 2
                    Label {
                        text: preview.time
                        textStyle.fontSize: FontSize.XXSmall
                        textStyle.color: isOwn ? ownMetaColor : metaColor
                        verticalAlignment: VerticalAlignment.Center
                    }
                    ImageView {
                        visible: isOwn
                        imageSource: "asset:///images/read.png"
                        preferredWidth: 28; preferredHeight: 28
                        leftMargin: 8
                        verticalAlignment: VerticalAlignment.Center
                    }
                }
            }

            ImageView {
                visible: nativeStyle && !isOwn
                imageSource: facePath !== "" ? facePath : "asset:///images/default_avatar.png"
                preferredWidth: faceSize; preferredHeight: faceSize
                minWidth: faceSize; maxWidth: faceSize
                leftMargin: cardPadding
                scalingMethod: ScalingMethod.AspectFill
                verticalAlignment: VerticalAlignment.Top
            }
        }
    }
}
