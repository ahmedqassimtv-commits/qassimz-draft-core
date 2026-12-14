.pragma library
// Placeholder pictures for demo media, until the engine supplies real thumbnails and frames.
// Each scene: [top colour, middle colour, bottom colour].
var stops = {
    felucca: ["#2b1d4a", "#c8571e", "#141026"],
    drone:   ["#2a5d8a", "#7c9a3a", "#3c4a1a"],
    market:  ["#5a3a1a", "#8a5a2a", "#1c140c"],
    village: ["#3b7fd1", "#d8a04a", "#6a4a2a"],
    title:   ["#0e1430", "#1a1a2a", "#050508"],
    desert:  ["#e0b070", "#c07a3a", "#5a3a1a"],
    night:   ["#0a1430", "#2a2a5a", "#e0a040"],
    river:   ["#0b97a4", "#086570", "#05454c"],
    music:   ["#ad33c0", "#6a1a7a", "#4f005f"],
    black:   ["#000000", "#000000", "#000000"]   // an empty monitor
}
function get(name) { return stops[name] || stops.felucca }
