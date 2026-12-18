//! Opt-in far sun cascade skip, adapted from pascalvodka-V100.
//! Only accept an aligned four-cell atlas. Unrecognised views always render.
use super::D3D12_VIEWPORT;
pub(super) fn enabled() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| {
        std::env::var("LARP_SKIP_SHADOW_MESH").is_ok_and(|v| v.trim().eq_ignore_ascii_case("far"))
    })
}
#[inline]
pub(super) fn skip(atlas: (u32, u32), views: &[D3D12_VIEWPORT]) -> bool {
    if atlas.0 == 0 || views.len() != 1 {
        return false;
    }
    let v = &views[0];
    cascade(atlas, v.Width, v.Height, v.TopLeftX, v.TopLeftY)
}
fn cascade((w, h): (u32, u32), width: f32, height: f32, x: f32, y: f32) -> bool {
    if !(width >= 1.0
        && width == height
        && width.fract() == 0.0
        && x >= 0.0
        && y >= 0.0
        && x + width <= w as f32
        && y + height <= h as f32)
    {
        return false;
    }
    let n = width as u32;
    if w % n != 0
        || h % n != 0
        || (w / n).checked_mul(h / n) != Some(4)
        || x % width != 0.0
        || y % height != 0.0
    {
        return false;
    }
    (y / height) as u32 * (w / n) + (x / width) as u32 >= 2
}
#[test]
fn keep_near_lamps_and_unknown_layouts() {
    for k in 0..4 {
        assert_eq!(
            cascade((768, 3072), 768., 768., 0., 768. * k as f32),
            k >= 2
        );
        assert_eq!(
            cascade(
                (2048, 2048),
                1024.,
                1024.,
                (k % 2) as f32 * 1024.,
                (k / 2) as f32 * 1024.
            ),
            k >= 2
        );
    }
    assert!(!cascade((768, 768), 768., 768., 0., 0.));
    assert!(!cascade((768, 3072), 768., 768., 0., 1535.));
    assert!(!cascade((768, 3072), 768., 768., 0., f32::NAN));
    assert!(!cascade((768, 3072), 768., 384., 0., 1536.));
    assert!(!skip((0, 0), &[]));
}
