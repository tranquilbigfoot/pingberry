import bb.cascades 1.2

// Text with modern emoji, in color; the phone only knows those up to about 2015.
// In its own file because fonts need a newer version of Cascades than main.qml.
TextStyleDefinition {
    base: SystemDefaults.TextStyles.BodyText
    rules: [
        FontFaceRule {
            source: "asset:///emoji/emoji.ttf"
            fontFamily: "ChatEmoji"
        }
    ]
    fontFamily: "ChatEmoji, sans-serif"
}
