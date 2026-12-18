import QtQuick

// Lyra palette 1.0 (sRGB), matching LyraReaderTheme on macOS.
// PDF pixels retain the source document colors; these tokens style the application.
QtObject {
    property bool dark: false
    readonly property color windowBg: dark ? "#201F1D" : "#FAFAFA"
    readonly property color titlebarBg: dark ? "#24221F" : "#F4F1EC"
    readonly property color toolbarBg: dark ? "#28251F" : "#F7F4EF"
    readonly property color tabbarBg: dark ? "#211F1C" : "#F0EBE3"
    readonly property color sidebarBg: dark ? "#24221E" : "#F3EFE8"
    readonly property color panelBg: dark ? "#2B2823" : "#F8F6F2"
    readonly property color raisedBg: dark ? "#343029" : "#FFFDFA"
    readonly property color menuBg: dark ? "#343029" : "#FFFDFA"
    readonly property color fieldBg: dark ? "#1F1D1A" : "#FFFDFA"
    readonly property color canvasBg: dark ? "#171716" : "#E7E2D9"
    readonly property color emptyBg: dark ? "#1B1A18" : "#EEEAE3"
    readonly property color statusbarBg: dark ? "#24221F" : "#F4F1EC"
    readonly property color documentInk: "#302B25"
    // Match the Mac native source-flash textures, independently of paper colour.
    readonly property color aiSourceFull: "#66FFB000"
    readonly property color aiSourceSoft: "#3DFFB000"
    readonly property color aiSourceFaint: "#1AFFB000"
    // Transparent artwork is previewed on original paper, independently of the UI theme.
    readonly property color documentPaper: "#FFFFFF"
    readonly property color textPrimary: dark ? "#F1ECE3" : "#302B25"
    readonly property color textSecondary: dark ? "#C8BFAF" : "#655C50"
    readonly property color textTertiary: dark ? "#B4A995" : "#675C50"
    readonly property color textPlaceholder: dark ? "#B0A38F" : "#786E62"
    readonly property color textDisabled: dark ? "#736D62" : "#A79E90"
    readonly property color iconPrimary: dark ? "#D4C9B7" : "#5F564B"
    readonly property color iconSecondary: dark ? "#ADA18C" : "#7B7062"
    readonly property color border: dark ? "#494237" : "#DDD6CA"
    readonly property color separator: dark ? "#3C362E" : "#E5DFD5"
    readonly property color controlBorder: dark ? "#9A8B73" : "#8C8173"
    readonly property color pageEdge: dark ? "#5C5345" : "#C7BFAF"
    readonly property color historyScrim: dark ? Qt.rgba(0,0,0,.1) : Qt.rgba(documentInk.r,documentInk.g,documentInk.b,.1)
    readonly property color coverShadow: dark ? Qt.rgba(0, 0, 0, .1) : Qt.rgba(documentInk.r, documentInk.g, documentInk.b, .04)
    readonly property color scrollThumb: dark ? "#8D806D" : "#837968"
    readonly property color scrollThumbHover: dark ? "#AD9A7A" : "#746653"
    readonly property color accent: dark ? "#E7C07B" : "#88611B"
    readonly property color accentHover: dark ? "#F2D49F" : "#6E4C10"
    readonly property color accentPressed: dark ? "#D6A654" : "#573B09"
    readonly property color accentFg: dark ? "#2D2417" : "#FFFFFF"
    readonly property color accentSoft: dark ? "#3B3122" : "#F8EDD6"
    readonly property color accentBorder: dark ? "#C99B4F" : "#9F752D"
    readonly property color hoverBg: dark ? "#3B3429" : "#EDE7DE"
    readonly property color pressedBg: dark ? "#4B3C27" : "#E1D7C7"
    readonly property color selectedBg: dark ? "#514022" : "#F5DEB3"
    readonly property color selectedFg: dark ? "#F5DEB3" : "#5B4319"
    readonly property color inactiveSelectionBg: dark ? "#38342D" : "#E9E2D8"
    readonly property color inactiveSelectionFg: dark ? "#C0B5A4" : "#665C50"
    readonly property color focusRing: dark ? "#E7C07B" : "#9A6A19"
    readonly property color menuSelectedBg: dark ? "#514022" : "#F5DEB3"
    readonly property color menuSelectedFg: dark ? "#F5DEB3" : "#4C391C"
    readonly property color textSelectionBg: dark ? "#5B4828" : "#E8D9AF"
    readonly property color textSelectionFg: dark ? "#FFF4DE" : "#302B25"
    readonly property color searchMatchBg: dark ? "#4C4025" : "#F7E8A4"
    readonly property color searchMatchFg: dark ? "#F6E5AC" : "#342710"
    readonly property color searchCurrentBg: dark ? "#7A571F" : "#E6B764"
    readonly property color searchCurrentFg: dark ? "#FFF8E7" : "#342710"
    readonly property color bookmark: dark ? "#E7C07B" : "#9A6A19"
    readonly property color noteBgLight: "#FFF0E6"
    readonly property color noteBgDark: "#463126"
    readonly property color noteFgLight: "#8A4C26"
    readonly property color noteFgDark: "#F3BD94"
    readonly property color noteBg: dark ? noteBgDark : noteBgLight
    readonly property color noteFg: dark ? noteFgDark : noteFgLight
    // Stickers use the paper's note tokens. Inline comments retain their markup
    // tint and opaque badge; neither palette follows the containing window.
    function noteIconColors(state, nightPaper, highlight) {
        if (highlight === null) {
            const base = nightPaper ? noteBgDark : noteBgLight;
            const ink = nightPaper ? noteFgDark : noteFgLight;
            const amount = [0, .24, .36][state];
            const paper = Qt.rgba(base.r * (1 - amount) + ink.r * amount,
                                  base.g * (1 - amount) + ink.g * amount,
                                  base.b * (1 - amount) + ink.b * amount, 1);
            return {paper: paper, fold: paper, ink: ink};
        }
        const table = nightPaper
            ? [["#413B2E", "#534A35", "#C1AB7F"], ["#4A4231", "#60533B", "#D3BC8C"], ["#51452F", "#6D5938", "#E7C07B"]]
            : [["#F5ECD7", "#E8DABE", "#857252"], ["#EFE0BC", "#DFCCA0", "#79613A"], ["#EBD7A6", "#D7BB7D", "#735423"]];
        const values = table[state];
        let paper = Qt.color(values[0]), fold = Qt.color(values[1]);
        if (highlight !== null) {
            const amount = nightPaper ? .28 : .4, neutral = Math.max(paper.r, paper.g, paper.b);
            paper = Qt.rgba((nightPaper ? paper.r : neutral) * (1 - amount) + highlight.r * amount,
                            (nightPaper ? paper.g : neutral) * (1 - amount) + highlight.g * amount,
                            (nightPaper ? paper.b : neutral) * (1 - amount) + highlight.b * amount, 1);
            // Small tinted markers need a distinct hover/open step without changing
            // the markup's stored color, opacity or the artwork's silhouette.
            const feedback = [0, .18, .28][state], target = nightPaper ? 1 : 0;
            paper = Qt.rgba(paper.r * (1 - feedback) + target * feedback,
                            paper.g * (1 - feedback) + target * feedback,
                            paper.b * (1 - feedback) + target * feedback, 1);
            fold = Qt.rgba(paper.r * .86, paper.g * .86, paper.b * .86, 1);
        }
        return {paper: paper, fold: fold, ink: Qt.color(values[2])};
    }
    readonly property color successBg: dark ? "#243A2D" : "#E9F3ED"
    readonly property color successFg: dark ? "#96CBA9" : "#2F6F53"
    readonly property color warningBg: dark ? "#40351F" : "#FFF2D4"
    readonly property color warningFg: dark ? "#E7C477" : "#845E16"
    readonly property color errorBg: dark ? "#472B29" : "#FCECE8"
    readonly property color errorFg: dark ? "#F0A59E" : "#AA3D36"
    readonly property color infoBg: dark ? "#293841" : "#EAF1F5"
    readonly property color infoFg: dark ? "#A6C8DE" : "#386783"
}
