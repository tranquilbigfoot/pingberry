import bb.cascades 1.2

// Like EmojiStyle.qml, with the emoji of Twitter. Anything they lack is in Google's.
TextStyleDefinition {
    base: SystemDefaults.TextStyles.BodyText
    rules: [
        FontFaceRule {
            source: "asset:///emoji/twemoji.ttf"
            fontFamily: "ChatTwemoji"
        },
        FontFaceRule {
            source: "asset:///emoji/emoji.ttf"
            fontFamily: "ChatEmoji"
        }
    ]
    fontFamily: "ChatTwemoji, ChatEmoji, sans-serif"
}
