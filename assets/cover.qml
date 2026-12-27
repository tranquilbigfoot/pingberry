import bb.cascades 1.0

// The summary in the recents window (the Active Frame). The image and the text
// are set from MatrixClient::updateCover(): a call if there is one (the other
// side's picture and name), then a missed call, then unread messages, then
// "No new messages". Everything stays inside the tile: the image takes at most
// half of the height, and the text gets the rest, so nothing spills out.
Container {
    id: coverRoot
    objectName: "coverRoot"
    layout: StackLayout {}
    horizontalAlignment: HorizontalAlignment.Fill
    verticalAlignment: VerticalAlignment.Fill
    leftPadding: 16; rightPadding: 16; topPadding: 16; bottomPadding: 16
    background: Color.create("#1A1A26")

    // The image at most half of the tile, so the text always fits inside it
    property int imageSize: 160

    attachedObjects: [
        LayoutUpdateHandler {
            onLayoutFrameChanged: {
                if (layoutFrame.height > 0)
                    coverRoot.imageSize = Math.max(64, Math.min(160, Math.floor(layoutFrame.height / 2) - 24));
            }
        }
    ]

    ImageView {
        objectName: "coverImage"
        imageSource: "asset:///images/logo.png"
        horizontalAlignment: HorizontalAlignment.Center
        preferredWidth: coverRoot.imageSize
        preferredHeight: coverRoot.imageSize
        scalingMethod: ScalingMethod.AspectFit // the default Fill stretches it
    }
    Label {
        objectName: "coverText"
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Center
        multiline: true
        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
        text: qsTr("No new messages")
        textStyle {
            color: Color.White
            fontSize: FontSize.Medium
            textAlign: TextAlign.Center
        }
    }
}
