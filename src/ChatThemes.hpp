#ifndef CHATTHEMES_HPP
#define CHATTHEMES_HPP

// Made by branding/make-themes.js, together with assets/images/themes
struct ChatTheme {
    const char *name;
    const char *accent;     // buttons, tabs and highlights
    const char *metaLight;  // the time in our own bubbles, on a bright theme
    const char *metaDark;   // and on a dark one
};

// The first is the default
static const ChatTheme CHAT_THEMES[] = {
    { "berry", "#9A52BE", "#754290", "#C7A0DB" },
    { "blue", "#2F7FD6", "#2A62A1", "#8DB9E8" },
    { "teal", "#12908F", "#16686A", "#7DC2C1" },
    { "green", "#2F934F", "#296A40", "#8DC49E" },
    { "gold", "#A67C0C", "#765B14", "#CEB779" },
    { "orange", "#CC6212", "#8F4A18", "#E3A97D" },
    { "pink", "#D0457F", "#9B3964", "#E599B9" },
    { "slate", "#64768C", "#485362", "#AAB4C0" }
};
static const int CHAT_THEME_COUNT = 8;

#endif
