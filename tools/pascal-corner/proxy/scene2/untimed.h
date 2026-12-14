#pragma once
// Heuristic for untimed runs. No CPU readback or guesses about GPU counters.
namespace untimed {
constexpr bool shade(unsigned samples,unsigned slots,bool tiled,bool counted,bool six){
    return six && tiled && !counted && slots>=2 && samples>=32;
}
constexpr bool single(unsigned samples,unsigned slots,bool prepass,bool alpha){
    return !alpha && (prepass || (slots<=4 && samples<=16));
}
// A later prefix can replace an earlier prefix only if it includes every
// earlier primitive in the same order. Reversing this rule changes equal-Z ties.
constexpr bool covers(bool shadow,bool indirect,bool counted,unsigned before,unsigned after){
    return before==after || (!indirect && !counted && (shadow || after>before));
}
constexpr bool repeat(bool shadow,bool sameDraw,bool indexed,bool counted,bool sameCount){
    return sameDraw && (!counted || (indexed && sameCount)) && (shadow || !counted);
}
}
