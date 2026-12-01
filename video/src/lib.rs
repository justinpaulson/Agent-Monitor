//! Agent Monitor demo clip.
//!
//! The device stays in one place for the whole clip and its screen changes with
//! time; each scene only adds the caption beside it. The screen is drawn on the
//! firmware's own 135 x 240 grid, so it matches firmware/src/main.rs.
//!
//!   cargo run --release -- render -o ../docs/demo.mp4
use fframes::{AudioMap, Color, Duration, FFramesContext, Frame, Scene, Scenes, Svgr, Video, include_media_dir};

include_media_dir!(pub struct AgentmonVideoMedia, "media");

pub const WIDTH: usize = 1920;
pub const HEIGHT: usize = 1080;

const FONT: &str = "DM Sans";
const WEIGHT: u16 = 500;
const BG: &str = "#101116";
const TEXT: &str = "#eef0f5";
const MUTED: &str = "#9a9dad";
const ACCENT: &str = "#d97757";
const BLUE: &str = "#4696ff";
const AMBER: &str = "#ffb000";
const GREEN: &str = "#3cd26e";
const DIM: &str = "#464650";
const GREY: &str = "#828291";
const LIGHT: &str = "#bebecd";
const TRACK: &str = "#26262c";
const TEAL: &str = "#19c3a0";

const CLAUDE_LOGO: &str = "m4.7144 15.9555 4.7174-2.6471.079-.2307-.079-.1275h-.2307l-.7893-.0486-2.6956-.0729-2.3375-.0971-2.2646-.1214-.5707-.1215-.5343-.7042.0546-.3522.4797-.3218.686.0608 1.5179.1032 2.2767.1578 1.6514.0972 2.4468.255h.3886l.0546-.1579-.1336-.0971-.1032-.0972L6.973 9.8356l-2.55-1.6879-1.3356-.9714-.7225-.4918-.3643-.4614-.1578-1.0078.6557-.7225.8803.0607.2246.0607.8925.686 1.9064 1.4754 2.4893 1.8336.3643.3035.1457-.1032.0182-.0728-.164-.2733-1.3539-2.4467-1.445-2.4893-.6435-1.032-.17-.6194c-.0607-.255-.1032-.4674-.1032-.7285L6.287.1335 6.6997 0l.9957.1336.419.3642.6192 1.4147 1.0018 2.2282 1.5543 3.0296.4553.8985.2429.8318.091.255h.1579v-.1457l.1275-1.706.2368-2.0947.2307-2.6957.0789-.7589.3764-.9107.7468-.4918.5828.2793.4797.686-.0668.4433-.2853 1.8517-.5586 2.9021-.3643 1.9429h.2125l.2429-.2429.9835-1.3053 1.6514-2.0643.7286-.8196.85-.9046.5464-.4311h1.0321l.759 1.1293-.34 1.1657-1.0625 1.3478-.8804 1.1414-1.2628 1.7-.7893 1.36.0729.1093.1882-.0183 2.8535-.607 1.5421-.2794 1.8396-.3157.8318.3886.091.3946-.3278.8075-1.967.4857-2.3072.4614-3.4364.8136-.0425.0304.0486.0607 1.5482.1457.6618.0364h1.621l3.0175.2247.7892.522.4736.6376-.079.4857-1.2142.6193-1.6393-.3886-3.825-.9107-1.3113-.3279h-.1822v.1093l1.0929 1.0686 2.0035 1.8092 2.5075 2.3314.1275.5768-.3218.4554-.34-.0486-2.2039-1.6575-.85-.7468-1.9246-1.621h-.1275v.17l.4432.6496 2.3436 3.5214.1214 1.0807-.17.3521-.6071.2125-.6679-.1214-1.3721-1.9246L14.38 17.959l-1.1414-1.9428-.1397.079-.674 7.2552-.3156.3703-.7286.2793-.6071-.4614-.3218-.7468.3218-1.4753.3886-1.9246.3157-1.53.2853-1.9004.17-.6314-.0121-.0425-.1397.0182-1.4328 1.9672-2.1796 2.9446-1.7243 1.8456-.4128.164-.7164-.3704.0667-.6618.4008-.5889 2.386-3.0357 1.4389-1.882.929-1.0868-.0062-.1579h-.0546l-6.3385 4.1164-1.1293.1457-.4857-.4554.0608-.7467.2307-.2429 1.9064-1.3114Z";
const CODEX_LOGO: &str = "M22.2819 9.8211a5.9847 5.9847 0 0 0-.5157-4.9108 6.0462 6.0462 0 0 0-6.5098-2.9A6.0651 6.0651 0 0 0 4.9807 4.1818a5.9847 5.9847 0 0 0-3.9977 2.9 6.0462 6.0462 0 0 0 .7427 7.0966 5.98 5.98 0 0 0 .511 4.9107 6.051 6.051 0 0 0 6.5146 2.9001A5.9847 5.9847 0 0 0 13.2599 24a6.0557 6.0557 0 0 0 5.7718-4.2058 5.9894 5.9894 0 0 0 3.9977-2.9001 6.0557 6.0557 0 0 0-.7475-7.0729zm-9.022 12.6081a4.4755 4.4755 0 0 1-2.8764-1.0408l.1419-.0804 4.7783-2.7582a.7948.7948 0 0 0 .3927-.6813v-6.7369l2.02 1.1686a.071.071 0 0 1 .038.052v5.5826a4.504 4.504 0 0 1-4.4945 4.4944zm-9.6607-4.1254a4.4708 4.4708 0 0 1-.5346-3.0137l.142.0852 4.783 2.7582a.7712.7712 0 0 0 .7806 0l5.8428-3.3685v2.3324a.0804.0804 0 0 1-.0332.0615L9.74 19.9502a4.4992 4.4992 0 0 1-6.1408-1.6464zM2.3408 7.8956a4.485 4.485 0 0 1 2.3655-1.9728V11.6a.7664.7664 0 0 0 .3879.6765l5.8144 3.3543-2.0201 1.1685a.0757.0757 0 0 1-.071 0l-4.8303-2.7865A4.504 4.504 0 0 1 2.3408 7.872zm16.5963 3.8558L13.1038 8.364 15.1192 7.2a.0757.0757 0 0 1 .071 0l4.8303 2.7913a4.4944 4.4944 0 0 1-.6765 8.1042v-5.6772a.79.79 0 0 0-.407-.667zm2.0107-3.0231l-.142-.0852-4.7735-2.7818a.7759.7759 0 0 0-.7854 0L9.409 9.2297V6.8974a.0662.0662 0 0 1 .0284-.0615l4.8303-2.7866a4.4992 4.4992 0 0 1 6.6802 4.66zM8.3065 12.863l-2.02-1.1638a.0804.0804 0 0 1-.038-.0567V6.0742a4.4992 4.4992 0 0 1 7.3757-3.4537l-.142.0805L8.704 5.459a.7948.7948 0 0 0-.3927.6813zm1.0976-2.3654l2.602-1.4998 2.6069 1.4998v2.9994l-2.5974 1.4997-2.6067-1.4997Z";

/// (name, small label, title lines, body lines, seconds)
const SCENES: usize = 10;
const CAPTIONS: [(&str, &str, [&str; 2], [&str; 2], f32); SCENES] = [
    ("Intro", "MEET", ["Agent Monitor", ""], ["A tiny desk display for", "your AI coding agents."], 3.6),
    ("Overview", "AT A GLANCE", ["Every agent,", "one screen"], ["Working, waiting and done,", "for Claude Code and Codex."], 5.0),
    ("Usage", "YOUR PLAN", ["See what", "is left"], ["Weekly and 5-hour allowance,", "draining as you use it."], 4.6),
    ("NeedsYou", "NEEDS YOU", ["Glows when", "it is your turn"], ["A slow amber glow the moment", "a session is waiting on you."], 5.0),
    ("Details", "ONE PRESS", ["The details,", "per session"], ["Time worked, tokens, files", "changed and tool calls."], 4.6),
    ("Turn", "TURN IT", ["Tip it over.", "It follows."], ["On its side, both agents", "sit side by side."], 5.4),
    ("Setup", "SET IT UP", ["Plug in.", "Double-click."], ["Works over USB or Bluetooth.", "Nothing to solder or wire."], 4.2),
    ("Hack", "OPEN SOURCE", ["Plug it in.", "Make it yours."], ["Fully customizable. Flash your", "own firmware over USB."], 4.8),
    ("Custom", "UNDER THE HOOD", ["", ""], ["", ""], 9.6),
    ("Outro", "GET ONE GOING", ["Agent Monitor", ""], ["agentmon.justinpaulson.com", "github.com/justinpaulson/Agent-Monitor"], 4.4),
];

/// What is inside, listed beside the device in the "Custom" scene.
const SPECS: [(&str, &str); 7] = [
    ("Brain", "ESP32-S3, dual core, 240 MHz"),
    ("Memory", "8 MB flash, 8 MB RAM"),
    ("Screen", "1.14 in colour, 135 x 240"),
    ("Radio", "Wi-Fi and Bluetooth"),
    ("Senses", "Motion, microphone, infrared"),
    ("Sound", "Speaker and 2 buttons"),
    ("Power", "250 mAh battery, USB-C"),
];

/// How long each custom screen stays up; after these they flick past quickly.
const CUSTOM_HOLDS: [f32; 8] = [1.2, 1.1, 1.0, 0.9, 0.8, 0.7, 0.6, 0.5];

/// When each scene starts, in seconds from the start of the clip.
fn starts() -> [f32; SCENES + 1] {
    let mut out = [0.0; SCENES + 1];
    for i in 0..SCENES {
        out[i + 1] = out[i] + CAPTIONS[i].4;
    }
    out
}

/// Like `ease`, but overshoots the end a little before settling (a bounce).
fn back_out(t: f32, start: f32, seconds: f32) -> f32 {
    let p = clamp01((t - start) / seconds) - 1.0;
    1.0 + 2.2 * p * p * p + 1.2 * p * p
}
/// 0 up to 1 and back to 0 over `seconds` from `start`.
fn bump(t: f32, start: f32, seconds: f32) -> f32 {
    let p = clamp01((t - start) / seconds);
    (p * std::f32::consts::PI).sin()
}
fn clamp01(v: f32) -> f32 {
    v.clamp(0.0, 1.0)
}
/// 0 to 1 from `start` over `seconds`, fast then settling.
fn ease(t: f32, start: f32, seconds: f32) -> f32 {
    let p = clamp01((t - start) / seconds);
    1.0 - (1.0 - p).powi(3)
}
/// A slow breath between 0 and 1.
fn pulse(t: f32, period: f32) -> f32 {
    0.5 + 0.5 * (t / period * std::f32::consts::TAU).sin()
}

pub struct AgentmonVideoVideo<'a> {
    pub media: &'a AgentmonVideoMedia,
    captions: [Caption; SCENES],
}

impl<'a> AgentmonVideoVideo<'a> {
    pub fn new(media: &'a AgentmonVideoMedia) -> Self {
        Self { media, captions: std::array::from_fn(Caption) }
    }
}

impl std::fmt::Debug for AgentmonVideoVideo<'_> {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("AgentmonVideoVideo").finish()
    }
}

impl Video for AgentmonVideoVideo<'_> {
    const FPS: usize = 30;
    const WIDTH: usize = WIDTH;
    const HEIGHT: usize = HEIGHT;
    const BACKGROUND_COLOR: Color = Color::BLACK;

    fn duration(&self) -> Duration<'_> {
        Duration::Auto
    }
    fn audio(&self) -> AudioMap<'_> {
        AudioMap::none()
    }
    fn define_scenes(&self) -> Scenes<'_> {
        Scenes::from(self.captions.iter().map(|c| c as &dyn Scene).collect::<Vec<_>>())
    }

    fn render_frame<'a>(&'a self, frame: Frame, ctx: &FFramesContext<'a, '_>) -> Svgr<'a> {
        let t = frame.seconds();
        let s = starts();
        let waiting = t >= s[3] && t < s[4];
        // A soft light behind the device, amber while a session is waiting.
        let amber = ease(t, s[3], 0.6) * (1.0 - ease(t, s[4] - 0.3, 0.5));
        let glow_opacity = 0.10 + amber * (0.16 + 0.10 * pulse(t - s[3], 4.0));
        let glow_color = if amber > 0.02 { AMBER } else { "#5a6cff" };
        // The device rises into place at the start and drifts a little after that.
        let rise = (1.0 - ease(t, 0.0, 0.9)) * 60.0 + (t / 7.0 * std::f32::consts::TAU).sin() * 5.0;
        let side_pressed = (t - s[2]).abs() < 0.18;
        let front_pressed = (t - s[4]).abs() < 0.18;
        let _ = waiting;
        // In the "Turn" scene the device rocks a little, as if nudged, then
        // falls onto its side with a small bounce, and stands back up after.
        let fall = back_out(t, s[5] + 0.75, 0.75);
        let stand = ease(t, s[6] - 0.15, 0.7);
        let lean = bump(t, s[5] + 0.3, 0.5);
        let down = clamp01(fall) - stand; // 0 upright, 1 on its side
        let angle = -7.0 * lean - 90.0 * (fall - stand);
        let scale = 3.0 - 0.4 * down;
        // For the ending the device makes room for a Mac: it moves up and
        // shrinks, a laptop slides in below, and a cable joins the two.
        let desk = ease(t, s[7] + 0.1, 0.8) - ease(t, s[9] - 0.1, 0.7);
        let scale = scale - 0.75 * desk;
        let centre_x = 610.0 - 50.0 * down + 120.0 * desk;
        let centre_y = 540.0 + rise - 128.0 * desk;
        let port_y = centre_y + 150.0 * scale; // the USB-C port, bottom centre
        let plugged_at = s[7] + 2.0;
        let cable = ease(t, s[7] + 1.1, 0.9); // 0 coiled at the Mac, 1 plugged in
        let cable_path = format!("M 480 872 C 600 872, {centre_x} 940, {centre_x} {}", port_y + 26.0);
        // A dot of light runs up the cable each time new firmware goes over.
        let sends = flash_times(&s);
        let sending = sends.iter().map(|at| t - at).filter(|d| *d >= -0.28 && *d < 0.0).fold(f32::MIN, f32::max);
        let spark = if sending > f32::MIN { 1.0 + sending / 0.28 } else { -1.0 };
        let code_lines: Vec<Svgr> = CODE
            .iter()
            .enumerate()
            .map(|(i, (indent, width, color))| {
                // Lines type themselves in after the plug goes in, then keep
                // scrolling by a line on every send.
                let shown = clamp01((t - plugged_at - 0.2 - i as f32 * 0.16) / 0.3);
                fframes::svgr!(<rect x={100.0 + *indent as f32 * 22.0} y={600.0 + i as f32 * 24.0} width={(*width as f32 * shown).max(0.1)}
                    height="10" rx="5" fill={*color} opacity={0.9 * shown} />)
            })
            .collect();
        // Measuring lines along the top and left edges, so its size is clear
        // next to the Mac (which is not drawn to scale).
        let ruler = ease(t, s[8] + 0.9, 0.7) - ease(t, s[9] - 0.5, 0.35);
        let (half_w, half_h) = (79.5 * scale, 150.0 * scale);
        let (left, right, top, bottom) = (centre_x - half_w, centre_x + half_w, centre_y - half_h, centre_y + half_h);
        let (rule_y, rule_x) = (top - 30.0, left - 34.0);
        let label_y = top + 150.0; // the height label sits above the Mac
        let grow = |from: f32, to: f32| from + (to - from) * ruler;
        let sent = sends.iter().filter(|at| t >= **at).count();
        let upload = sends.iter().map(|at| t - at).filter(|d| *d >= -0.28 && *d < 0.25).fold(f32::MIN, f32::max);
        let uploading = if upload > f32::MIN { clamp01((upload + 0.28) / 0.28) } else { 0.0 };

        fframes::svgr!(
            <svg xmlns="http://www.w3.org/2000/svg" width={WIDTH} height={HEIGHT} viewBox="0 0 1920 1080">
                <defs>
                    <radialGradient id="halo" cx="0.5" cy="0.5" r="0.5">
                        <stop offset="0" stop-color={glow_color} stop-opacity="1" />
                        <stop offset="1" stop-color={glow_color} stop-opacity="0" />
                    </radialGradient>
                </defs>
                <rect width="1920" height="1080" fill={BG} />
                <circle cx={centre_x} cy={centre_y} r="620" fill="url(#halo)" opacity={glow_opacity} />
                <g opacity={desk} transform={format!("translate({} {})", -40.0 - 220.0 * (1.0 - desk), 60.0 * (1.0 - desk))}>
                    <rect x="60" y="560" width="440" height="290" rx="16" fill="#2a2a31" />
                    <rect x="74" y="574" width="412" height="262" rx="6" fill="#0b0c10" />
                    <circle cx="92" cy="590" r="4" fill="#ff5f57" />
                    <circle cx="106" cy="590" r="4" fill="#febc2e" />
                    <circle cx="120" cy="590" r="4" fill="#28c840" />
                    <g>{code_lines}</g>
                    <rect x="100" y="806" width="360" height="8" rx="4" fill={TRACK} opacity={if sent > 0 || uploading > 0.0 { 1.0 } else { 0.0 }} />
                    <rect x="100" y="806" width={(360.0 * uploading).max(0.1)} height="8" rx="4" fill={GREEN} />
                    <path d="M 20 850 H 540 L 520 882 Q 518 886 512 886 H 48 Q 42 886 40 882 Z" fill="#3a3a44" />
                    <rect x="230" y="850" width="100" height="8" rx="4" fill="#22222a" />
                </g>
                <g opacity={clamp01(desk * 2.0 - 1.0)}>
                    <path d={cable_path.clone()} fill="none" stroke="#c9cbd6" stroke-width="7" stroke-linecap="round"
                        pathLength="1" stroke-dasharray="1" stroke-dashoffset={1.0 - cable} />
                    <rect x={centre_x - 13.0} y={port_y + 2.0 + (1.0 - cable) * 40.0} width="26" height="30" rx="5" fill="#c9cbd6" opacity={clamp01(cable * 4.0 - 3.0)} />
                    <path d={cable_path} fill="none" stroke={GREEN} stroke-width="7" stroke-linecap="round"
                        pathLength="1" stroke-dasharray="0.08 2" stroke-dashoffset={-spark} opacity={if spark >= 0.0 { 1.0 } else { 0.0 }} />
                </g>
                <g opacity={clamp01(ruler * 3.0)} stroke={LIGHT} stroke-width="3" stroke-linecap="round" font-family={FONT} font-weight={WEIGHT}>
                    <path d={format!("M {left} {} V {}  M {right} {} V {}", rule_y - 12.0, rule_y + 12.0, rule_y - 12.0, rule_y + 12.0)} />
                    <path d={format!("M {left} {rule_y} H {}  M {right} {rule_y} H {}", grow(left, centre_x - 84.0), grow(right, centre_x + 84.0))} />
                    <path d={format!("M {} {top} H {}  M {} {bottom} H {}", rule_x - 12.0, rule_x + 12.0, rule_x - 12.0, rule_x + 12.0)} />
                    <path d={format!("M {rule_x} {top} V {}  M {rule_x} {bottom} V {}", grow(top, label_y - 84.0), grow(bottom, label_y + 84.0))} />
                    <text x={centre_x} y={rule_y + 13.0} text-anchor="middle" font-size="38" stroke="none" fill={TEXT} opacity={ruler}>"2.4 cm"</text>
                    <text x={rule_x} y={label_y + 13.0} text-anchor="middle" font-size="38" stroke="none" fill={TEXT} opacity={ruler}
                        transform={format!("rotate(-90 {rule_x} {label_y})")}>"4.8 cm"</text>
                </g>
                <g transform={format!("translate({centre_x} {centre_y}) rotate({angle}) scale({scale}) translate(-79.5 -150)")}>
                    <rect x="157" y="62" width="7" height="46" rx="3" fill={if side_pressed { "#8a8a98" } else { "#3a3a44" }} />
                    <rect width="159" height="300" rx="18" fill="#2a2a31" />
                    <rect x="12" y="14" width="135" height="240" rx="6" fill="#000" />
                    <g transform="translate(12 14)" font-family={FONT} font-weight={WEIGHT}>
                        {screen(t, &s)}
                    </g>
                    <rect x="12" y="264" width="135" height="24" rx="8" fill={if front_pressed { "#6a6a78" } else { "#3a3a44" }} />
                </g>
                {ctx.render_scenes(&frame)}
            </svg>
        )
    }
}

/// What the screen shows at a moment. It dips to black for a moment at each
/// change of page, the way the real one redraws.
fn screen<'a>(t: f32, s: &[f32; SCENES + 1]) -> Svgr<'a> {
    // The picture turns once the device has settled on its side, and again
    // once it is back on its feet.
    let (turned, back) = (s[5] + 1.5, s[6] + 0.5);
    let (custom, restored) = (flash_times(s)[0], s[9] + 0.3);
    let nearest = [s[2], s[3], s[4], s[5], turned, back, custom, restored].iter().map(|b| (t - b).abs()).fold(f32::MAX, f32::min);
    let opacity = clamp01(nearest / 0.16);
    let content = if t < s[2] {
        // Counts change while the overview is up, so it reads as live.
        let claude = [if t > s[1] + 1.6 { 3 } else { 2 }, 0, if t > s[1] + 3.0 { 2 } else { 1 }];
        let codex = [1, 0, if t > s[1] + 2.3 { 2 } else { 1 }];
        overview(t, claude, codex, 0)
    } else if t < s[3] {
        let week = 100.0 - 38.0 * ease(t, s[2] + 0.5, 1.8);
        let session = 100.0 - 55.0 * ease(t, s[2] + 0.8, 1.8);
        agent_page(t, week, session, BLUE, "2", "WORKING", "2 sessions", false, 1)
    } else if t < s[4] {
        agent_page(t, 62.0, 45.0, AMBER, "1", "NEEDS YOU", "web-app", true, 1)
    } else if t < s[5] {
        detail_page()
    } else if t < turned {
        overview(t, [2, 0, 1], [1, 0, 1], 0)
    } else if t < back {
        overview_wide(t, [2, 0, 1], [1, 0, 1])
    } else if t < custom || t >= restored {
        overview(t, [0, 0, 3], [0, 0, 2], 0)
    } else {
        let sent = flash_times(s).iter().filter(|at| t >= **at).count();
        custom_screen(t, (sent - 1) % 8)
    };
    fframes::svgr!(<g opacity={opacity}>{content}</g>)
}

/// Stand-in lines of code on the Mac: (indent, width, colour).
const CODE: [(u32, u32, &str); 8] = [
    (0, 120, "#c58af9"), (1, 210, "#8ab4f8"), (1, 150, "#eef0f5"), (2, 240, "#3cd26e"),
    (2, 170, "#ffb000"), (1, 90, "#eef0f5"), (0, 60, "#c58af9"), (0, 190, "#8ab4f8"),
];

/// When each new custom screen lands on the device, in seconds from the start
/// of the clip: a few held long enough to read, then a quick run of them.
fn flash_times(s: &[f32; SCENES + 1]) -> Vec<f32> {
    let mut out = Vec::new();
    let mut at = s[8] + 0.5;
    let mut i = 0;
    while at < s[9] - 0.1 {
        out.push(at);
        at += CUSTOM_HOLDS.get(i).copied().unwrap_or(0.24);
        i += 1;
    }
    out
}

/// A small heading across the top of a custom screen.
fn custom_title<'a>(text: &'static str, fill: &'static str) -> Svgr<'a> {
    fframes::svgr!(<text x="67.5" y="26" text-anchor="middle" font-size="11" letter-spacing="1.5" fill={fill}>{text}</text>)
}

/// Things the screen could show instead, to make the point that it is yours
/// to reprogram. Drawn on the same 135 x 240 grid.
fn custom_screen<'a>(t: f32, which: usize) -> Svgr<'a> {
    match which {
        // A desk clock.
        0 => fframes::svgr!(<g text-anchor="middle">
            {custom_title("TUESDAY", GREY)}
            <text x="67.5" y="112" font-size="62" fill="#ffffff">"10"</text>
            <rect x="30" y="126" width="75" height="3" rx="1.5" fill={ACCENT} />
            <text x="67.5" y="186" font-size="62" fill={ACCENT}>"42"</text>
            <text x="67.5" y="222" font-size="11" fill={GREY}>"2 DEC"</text>
        </g>),
        // Weather.
        1 => {
            let rays: Vec<Svgr> = (0..8)
                .map(|i| fframes::svgr!(<rect x="65.5" y="34" width="4" height="12" rx="2" fill={AMBER}
                    transform={format!("rotate({} 67.5 82)", i as f32 * 45.0 + t * 40.0)} />))
                .collect();
            fframes::svgr!(<g text-anchor="middle">
                <rect width="135" height="240" fill="#0d2a4a" />
                {rays}
                <circle cx="67.5" cy="82" r="26" fill={AMBER} />
                <text x="67.5" y="170" font-size="50" fill="#ffffff">"72°"</text>
                <text x="67.5" y="196" font-size="12" letter-spacing="1" fill="#9cc4ff">"SUNNY"</text>
                <text x="67.5" y="222" font-size="11" fill="#6f95c9">"Tulsa"</text>
            </g>)
        }
        // A focus timer.
        2 => {
            let left = 0.72 - (t * 0.05).fract() * 0.2;
            fframes::svgr!(<g text-anchor="middle">
                {custom_title("FOCUS", "#ff6b6b")}
                <circle cx="67.5" cy="118" r="48" fill="none" stroke={TRACK} stroke-width="9" />
                <circle cx="67.5" cy="118" r="48" fill="none" stroke="#ff6b6b" stroke-width="9" stroke-linecap="round"
                    pathLength="1" stroke-dasharray={format!("{left} 2")} transform="rotate(-90 67.5 118)" />
                <text x="67.5" y="128" font-size="26" fill="#ffffff">"18:04"</text>
                <text x="67.5" y="206" font-size="11" fill={GREY}>"round 3 of 4"</text>
            </g>)
        }
        // A little face that looks around and blinks.
        3 => {
            let look = (t * 3.0).sin() * 6.0;
            let blink = if (t * 1.3).fract() > 0.9 { 0.12 } else { 1.0 };
            fframes::svgr!(<g>
                <rect width="135" height="240" fill="#19c3a0" />
                <ellipse cx="42" cy="104" rx="17" ry={24.0 * blink} fill="#ffffff" />
                <ellipse cx="93" cy="104" rx="17" ry={24.0 * blink} fill="#ffffff" />
                <circle cx={42.0 + look} cy="108" r={8.0 * blink} fill="#101116" />
                <circle cx={93.0 + look} cy="108" r={8.0 * blink} fill="#101116" />
                <path d="M 44 156 Q 67.5 182 91 156" fill="none" stroke="#101116" stroke-width="6" stroke-linecap="round" />
                <circle cx="24" cy="146" r="8" fill="#ff8fa3" opacity="0.8" />
                <circle cx="111" cy="146" r="8" fill="#ff8fa3" opacity="0.8" />
            </g>)
        }
        // Build status.
        4 => fframes::svgr!(<g text-anchor="middle">
            <rect width="135" height="240" fill="#0f3d22" />
            {custom_title("MAIN", "#8fe3ad")}
            <circle cx="67.5" cy="108" r="42" fill={GREEN} />
            <path d="M 48 108 L 62 122 L 88 94" fill="none" stroke="#0f3d22" stroke-width="9" stroke-linecap="round" stroke-linejoin="round" />
            <text x="67.5" y="186" font-size="17" letter-spacing="1" fill="#ffffff">"PASSING"</text>
            <text x="67.5" y="208" font-size="11" fill="#8fe3ad">"214 tests, 48s"</text>
        </g>),
        // A chart heading the right way.
        5 => {
            let bars: Vec<Svgr> = [22.0f32, 34.0, 30.0, 48.0, 58.0, 54.0, 76.0, 96.0]
                .into_iter()
                .enumerate()
                .map(|(i, h)| {
                    let h = h * (0.85 + 0.15 * (t * 6.0 + i as f32).sin());
                    fframes::svgr!(<rect x={10.0 + i as f32 * 14.8} y={204.0 - h} width="10" height={h} rx="3"
                        fill={if i == 7 { "#c58af9" } else { "#5a3d8a" }} />)
                })
                .collect();
            fframes::svgr!(<g>
                {custom_title("SIGN-UPS", "#c58af9")}
                <text x="10" y="70" font-size="34" fill="#ffffff">"1,284"</text>
                <text x="10" y="90" font-size="12" fill={GREEN}>"+18% this week"</text>
                {bars}
            </g>)
        }
        // Music.
        6 => {
            let bars: Vec<Svgr> = (0..9)
                .map(|i| {
                    let h = 14.0 + 62.0 * (0.5 + 0.5 * (t * (7.0 + i as f32 * 1.3) + i as f32 * 2.1).sin());
                    fframes::svgr!(<rect x={12.0 + i as f32 * 12.6} y={150.0 - h} width="8" height={h} rx="4" fill="#ff5fa2" />)
                })
                .collect();
            fframes::svgr!(<g text-anchor="middle">
                <rect width="135" height="240" fill="#2a0f2e" />
                {custom_title("NOW PLAYING", "#ff9cc8")}
                {bars}
                <text x="67.5" y="184" font-size="15" fill="#ffffff">"Deep Work Mix"</text>
                <rect x="14" y="204" width="107" height="4" rx="2" fill="#57305c" />
                <rect x="14" y="204" width={107.0 * (t * 0.11).fract()} height="4" rx="2" fill="#ff5fa2" />
            </g>)
        }
        // A dice roll.
        _ => {
            let spin = (t * 90.0) % 360.0;
            fframes::svgr!(<g text-anchor="middle">
                <rect width="135" height="240" fill="#3a2a05" />
                {custom_title("ROLL", AMBER)}
                <path d="M 67.5 58 L 116 86 L 116 142 L 67.5 170 L 19 142 L 19 86 Z" fill={AMBER}
                    transform={format!("rotate({} 67.5 114)", (spin / 20.0).sin() * 8.0)} />
                <text x="67.5" y="132" font-size="50" fill="#3a2a05">"20"</text>
                <text x="67.5" y="206" font-size="13" letter-spacing="1" fill="#ffffff">"CRITICAL HIT"</text>
            </g>)
        }
    }
}

fn battery<'a>() -> Svgr<'a> {
    fframes::svgr!(<g>
        <rect x="105.5" y="13.5" width="19" height="10" fill="none" stroke={GREEN} />
        <rect x="124.5" y="16.5" width="2" height="4" fill={GREEN} />
        <rect x="107" y="15" width="13" height="7" fill={GREEN} opacity="0.5" />
    </g>)
}

/// Four dots along the bottom: overview, Claude, Codex, status.
fn page_dots<'a>(page: usize, waiting: bool) -> Svgr<'a> {
    let dots: Vec<Svgr> = (0..4)
        .map(|i| {
            let fill = if i == 1 && waiting { AMBER } else if i == page { "#ffffff" } else { DIM };
            fframes::svgr!(<circle cx={46 + i * 14} cy="232" r={if i == 3 { 2 } else { 3 }} fill={fill} />)
        })
        .collect();
    fframes::svgr!(<g>{dots}</g>)
}

fn logo<'a>(path: &'static str, x: f32, y: f32, fill: &'static str) -> Svgr<'a> {
    fframes::svgr!(<path d={path} fill={fill} transform={format!("translate({x} {y}) scale(1.0833)")} />)
}

/// A slim usage row spanning from `x` to `right`.
fn overview_usage<'a>(label: &'static str, left: Option<u32>, x: f32, right: f32, y: f32, fill: &'static str, opacity: f32) -> Svgr<'a> {
    let pct = left.map(|v| format!("{v}%")).unwrap_or_else(|| "--".to_owned());
    let bar_x = x + 30.0;
    let bar_width = right - bar_x - 35.0;
    let width = (bar_width * left.unwrap_or(0) as f32 / 100.0).max(0.5);
    fframes::svgr!(<g>
        <text x={x} y={y + 3.0} font-size="8" letter-spacing="0.5" fill={GREY}>{label}</text>
        <rect x={bar_x} y={y - 3.0} width={bar_width} height="6" rx="3" fill={TRACK} />
        <rect x={bar_x} y={y - 3.0} width={width} height="6" rx="3" fill={fill} opacity={if left.is_some() { opacity } else { 0.0 }} />
        <text x={right} y={y + 4.0} text-anchor="end" font-size="11" fill={LIGHT}>{pct}</text>
    </g>)
}

/// One agent's block, `width` wide with its top-left corner at (x, top).
#[allow(clippy::too_many_arguments)]
fn overview_agent<'a>(
    t: f32, x: f32, top: f32, width: f32, path: &'static str, logo_fill: &'static str, accent: &'static str,
    counts: [u32; 3], week: Option<u32>, session: Option<u32>,
) -> Svgr<'a> {
    let inset = if width >= 130.0 { 8.0 } else { 6.0 };
    let first = x + inset + 26.0 + 21.0;
    let step = ((x + width - inset - 12.0 - first) / 2.0).floor();
    let cells: Vec<Svgr> = [("WORK", BLUE), ("YOU", AMBER), ("DONE", GREEN)]
        .into_iter()
        .enumerate()
        .map(|(k, (label, color))| {
            let cx = first + k as f32 * step;
            let on = counts[k] > 0;
            fframes::svgr!(<g text-anchor="middle">
                <text x={cx} y={top + 21.0} font-size="20" fill={if on { color } else { DIM }}>{counts[k].to_string()}</text>
                <text x={cx} y={top + 35.0} font-size="7.5" letter-spacing="0.5" fill={if on { LIGHT } else { "#6e6e7a" }}>{label}</text>
            </g>)
        })
        .collect();
    let glow = if counts[1] > 0 {
        fframes::svgr!(<rect x={x + 2.5} y={top - 3.5} width={width - 5.0} height="87" rx="8" fill="none" stroke={AMBER} opacity={0.45 + 0.55 * pulse(t, 4.0)} />)
    } else {
        Svgr::empty()
    };
    fframes::svgr!(<g>
        {glow}
        {logo(path, x + inset, top + 7.0, logo_fill)}
        {cells}
        {overview_usage("WEEK", week, x + inset, x + width - inset, top + 52.0, accent, 1.0)}
        {overview_usage("5 HR", session, x + inset, x + width - inset, top + 70.0, accent, 0.65)}
    </g>)
}

fn overview<'a>(t: f32, claude: [u32; 3], codex: [u32; 3], page: usize) -> Svgr<'a> {
    fframes::svgr!(<g>
        <text x="8" y="24" font-size="14" fill="#ffffff">"ALL"</text>
        {battery()}
        {overview_agent(t, 0.0, 42.0, 135.0, CLAUDE_LOGO, ACCENT, ACCENT, claude, Some(62), Some(45))}
        {overview_agent(t, 0.0, 136.0, 135.0, CODEX_LOGO, "#ffffff", TEAL, codex, Some(78), None)}
        {page_dots(page, claude[1] > 0)}
    </g>)
}

/// The overview on a device lying on its side: 240 x 135, drawn turned a
/// quarter so it reads the right way up once the device has fallen over.
fn overview_wide<'a>(t: f32, claude: [u32; 3], codex: [u32; 3]) -> Svgr<'a> {
    fframes::svgr!(<g transform="translate(135 0) rotate(90)">
        <text x="8" y="24" font-size="14" fill="#ffffff">"ALL"</text>
        <g transform="translate(105 0)">{battery()}</g>
        {overview_agent(t, 0.0, 40.0, 120.0, CLAUDE_LOGO, ACCENT, ACCENT, claude, Some(62), Some(45))}
        {overview_agent(t, 120.0, 40.0, 120.0, CODEX_LOGO, "#ffffff", TEAL, codex, Some(78), None)}
        <g transform="translate(53 -103)">{page_dots(0, false)}</g>
    </g>)
}

fn usage_row<'a>(label: &'static str, left: f32, y: f32, height: f32, opacity: f32) -> Svgr<'a> {
    fframes::svgr!(<g>
        <text x="8" y={y + 4.0} font-size="11" fill={GREY}>{label}</text>
        <text x="127" y={y + 4.0} text-anchor="end" font-size="11" fill={LIGHT}>{format!("{:.0}%", left)}</text>
        <rect x="8" y={y + 9.0} width="119" height={height} rx="3" fill={TRACK} />
        <rect x="8" y={y + 9.0} width={(119.0 * left / 100.0).max(0.5)} height={height} rx="3" fill={ACCENT} opacity={opacity} />
    </g>)
}

#[allow(clippy::too_many_arguments)]
fn agent_page<'a>(
    t: f32, week: f32, session: f32, color: &'static str, count: &'static str, state: &'static str,
    name: &'static str, waiting: bool, page: usize,
) -> Svgr<'a> {
    let glow = if waiting {
        fframes::svgr!(<rect x="5.5" y="108.5" width="124" height="109" rx="8" fill="none" stroke={AMBER} stroke-width="2" opacity={0.45 + 0.55 * pulse(t, 4.0)} />)
    } else {
        Svgr::empty()
    };
    fframes::svgr!(<g>
        {logo(CLAUDE_LOGO, 8.0, 6.0, ACCENT)}
        {battery()}
        {usage_row("WEEK", week, 48.0, 7.0, 1.0)}
        {usage_row("5 HR", session, 78.0, 6.0, 0.65)}
        {glow}
        <g text-anchor="middle">
            <text x="67" y="158" font-size="50" fill={if waiting { AMBER } else { "#ffffff" }}>{count}</text>
            <text x="67" y="185" font-size="13" letter-spacing="0.5" fill={color}>{state}</text>
            <text x="67" y="205" font-size="11" fill="#aaaab9">{name}</text>
        </g>
        {page_dots(page, waiting)}
    </g>)
}

fn detail_page<'a>() -> Svgr<'a> {
    let rows: Vec<Svgr> = [("Time", "12m 22s"), ("Tokens", "48.2k"), ("Files", "5"), ("Tools", "23")]
        .into_iter()
        .enumerate()
        .map(|(i, (label, value))| {
            let y = 150 + i * 20;
            fframes::svgr!(<g>
                <text x="8" y={y} font-size="11" fill={GREY}>{label}</text>
                <text x="127" y={y} text-anchor="end" font-size="11" fill="#ffffff">{value}</text>
            </g>)
        })
        .collect();
    fframes::svgr!(<g>
        {logo(CLAUDE_LOGO, 8.0, 6.0, ACCENT)}
        {battery()}
        {usage_row("WEEK", 62.0, 48.0, 7.0, 1.0)}
        <text x="8" y="110" font-size="15" fill="#ffffff">"web-app"</text>
        <text x="8" y="128" font-size="11" letter-spacing="0.5" fill={GREEN}>"DONE"</text>
        <text x="127" y="128" text-anchor="end" font-size="11" fill={GREY}>"1 of 2"</text>
        {rows}
        {page_dots(1, false)}
    </g>)
}

/// The words beside the device for one scene.
#[derive(Debug)]
struct Caption(usize);

impl Scene for Caption {
    fn name(&self) -> &'static str {
        CAPTIONS[self.0].0
    }
    fn duration(&self) -> Duration<'_> {
        Duration::Seconds(CAPTIONS[self.0].4)
    }

    fn render_frame<'a>(&'a self, frame: Frame, _ctx: &FFramesContext<'a, '_>) -> Svgr<'a> {
        let (_, label, title, body, seconds) = CAPTIONS[self.0];
        let t = frame.seconds();
        // Everything leaves together, a little faster than it arrived.
        let leave = if self.0 == SCENES - 1 { 0.0 } else { clamp01((t - (seconds - 0.3)) / 0.25) };
        let line = |start: f32, y: f32, size: u32, fill: &'static str, spacing: f32, text: &'static str| -> Svgr<'a> {
            let p = ease(t, start, 0.55);
            fframes::svgr!(<text x="990" y={y + (1.0 - p) * 46.0} opacity={p * (1.0 - leave)} font-family={FONT}
                font-weight={WEIGHT} font-size={size} letter-spacing={spacing} fill={fill}>{text}</text>)
        };
        if self.name() == "Custom" {
            // The parts list, one line at a time, instead of a headline.
            let rows: Vec<Svgr> = SPECS
                .iter()
                .enumerate()
                .map(|(i, (part, detail))| {
                    let p = ease(t, 0.5 + i as f32 * 0.28, 0.5);
                    let y = 372.0 + i as f32 * 82.0;
                    fframes::svgr!(<g opacity={p * (1.0 - leave)} transform={format!("translate({} 0)", (1.0 - p) * 40.0)}
                        font-family={FONT} font-weight={WEIGHT}>
                        <text x="990" y={y} font-size="26" letter-spacing="3" fill={MUTED}>{part.to_uppercase()}</text>
                        <text x="1180" y={y} font-size="42" fill={TEXT}>{*detail}</text>
                        <rect x="990" y={y + 28.0} width="830" height="2" fill={TRACK} />
                    </g>)
                })
                .collect();
            return fframes::svgr!(<g>
                {line(0.25, 190.0, 30, ACCENT, 5.0, label)}
                {line(0.33, 282.0, 76, TEXT, -2.0, "It can be anything.")}
                {rows}
            </g>);
        }
        let two = !title[1].is_empty();
        let top = if two { 388.0 } else { 452.0 };
        let after_title = if two { top + 250.0 } else { top + 130.0 };
        let small_body = body[1].len() > 30;
        fframes::svgr!(<g>
            {line(0.25, top, 30, ACCENT, 5.0, label)}
            {line(0.33, top + 112.0, 108, TEXT, -3.0, title[0])}
            {if two { line(0.41, top + 228.0, 108, TEXT, -3.0, title[1]) } else { Svgr::empty() }}
            {line(0.55, after_title + 68.0, 46, MUTED, 0.0, body[0])}
            {line(0.63, after_title + 132.0, if small_body { 38 } else { 46 }, if small_body { TEXT } else { MUTED }, 0.0, body[1])}
        </g>)
    }
}
