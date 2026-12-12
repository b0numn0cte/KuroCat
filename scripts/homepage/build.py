#!/usr/bin/env python3
"""Render the kurocat.cc homepage (zh + en + ru) from one template.

    python3 scripts/homepage/build.py

Inputs (this folder): template.html, zh.json, en.json, ru.json, release.json,
        fonts/ZCOOLKuaiLe-Regular.ttf, ../../homepage/assets/skins/index.json
Outputs: homepage/index.html, homepage/en/index.html, homepage/ru/index.html,
         homepage/assets/fonts/zcool-kuaile-subset.woff2 (only the glyphs the headlines use)

The skin wall comes from homepage/assets/skins/index.json; refresh it (and the images) with
`node scripts/homepage/render-skins.mjs` whenever the workshop gains skins.

Update release.json when a new version ships; the download links, sizes,
checksums and JSON-LD version all come from it. The FAQ list in each language
file feeds both the visible FAQ and the FAQPage JSON-LD, so they stay in sync.
"""
import hashlib
import html
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = {"zh": ROOT / "homepage" / "index.html", "en": ROOT / "homepage" / "en" / "index.html",
       "ru": ROOT / "homepage" / "ru" / "index.html"}

SITE = "https://kurocat.cc"
# Build code, hreflang, path on the site, label in the header pill, label in the footer.
# Every page links to the other two languages in its header and footer.
LANGS = (
    ("zh", "zh-CN", "/", "中文", "简体中文"),
    ("en", "en", "/en/", "EN", "English"),
    ("ru", "ru", "/ru/", "RU", "Русский"),
)
OG_LOCALES = {"zh": "zh_CN", "en": "en_US", "ru": "ru_RU"}
# The offers in the JSON-LD cost nothing; the currency is simply the one each page's readers use.
PRICE_CURRENCY = {"zh": "CNY", "en": "USD", "ru": "RUB"}
GITHUB_RELEASES = "https://github.com/chanke17/KuroCat/releases/latest"

ASSET_KEYS = {
    "mac": "mac", "win": "win",
    "debamd": "linDebAmd", "taramd": "linTarAmd",
    "debarm": "linDebArm", "tararm": "linTarArm",
}
ELECTRON_MAX_KB = 150 * 1024


def strip_tags(s):
    return re.sub(r"<[^>]+>", "", s)


def kb(n_bytes):
    return f"{int(n_bytes / 1024 + 0.5)} KB"  # half-up, so 818.5 KiB reads 819 KB everywhere


def asset_hash():
    """Cache-busting key: changes whenever any shipped script, style or skin bundle changes."""
    h = hashlib.sha1()
    home = ROOT / "homepage"
    for name in ("site.css", "site.js", "pet/spec.js", "pet/renderer.js", "pet/web-pet.js", "pet/skins.json",
                 "assets/skins/index.json"):
        h.update((home / name).read_bytes())
    return h.hexdigest()[:10]


def release_values(rel):
    v = {"version": rel["version"], "tag": rel["tag"], "date": rel["date"], "mirror": rel["mirror"], "build": asset_hash()}
    for short, key in ASSET_KEYS.items():
        a = rel["assets"][key]
        v[f"{short}_file"] = a["file"]
        v[f"{short}_size"] = kb(a["bytes"])
        v[f"{short}_sha"] = a["sha256"]
        v[f"{short}_cn"] = rel["mirrorFile"].format(file=a["file"])
        v[f"{short}_gh"] = rel["github"].format(file=a["file"])
        v[f"{short}_ratio"] = f"{(a['bytes'] / 1024) / ELECTRON_MAX_KB:.5f}"
    return v


def faq_html(items):
    out = []
    for i, (q, a) in enumerate(items):
        out.append(
            f'          <details class="qa"{" open" if i == 0 else ""}>\n'
            f'            <summary><span>{html.escape(q)}</span><svg class="i i-xs" aria-hidden="true"><use href="#i-down" /></svg></summary>\n'
            f'            <p>{html.escape(a)}</p>\n'
            f'          </details>'
        )
    return "\n".join(out)


WORKSHOP_PLAZA = "https://workshop.kurocat.cc/#plaza"
# Every string the page sets in the display face: headlines, pills, buttons, card titles of the
# download panel and the footer headings. Body copy stays on the system stack.
DISPLAY_KEYS = ("hero_h_a", "hero_h_b", "free", "ribbon", "s1_t", "s2_t", "s3_t", "s4_t", "s5_t",
                "skins_h", "dl_h", "faq_h", "close_h", "nav_skins", "nav_workshop", "nav_reward", "hero_try", "hero_dl",
                "s5_link", "skins_ws", "skins_plaza", "dl_cn", "lin_tar", "close_dl", "mac_t", "win_t",
                "lin_t", "modes_h", "mode_gamepad", "mode_tablet", "mode_music", "foot_c1", "foot_c2", "foot_c3", "foot_c4", "rw_t")


def skins_manifest():
    return json.loads((ROOT / "homepage" / "assets" / "skins" / "index.json").read_text(encoding="utf-8"))["skins"]


def wall_html(lang, d, skins):
    out = []
    for s in skins:
        title = s.get("titleEn") if lang != "zh" and s.get("titleEn") else s["title"]
        tag = f'<span class="card-tag">{html.escape(d["wall_official"])}</span>' if s["official"] else ""
        alt = d["wall_alt"].replace("{t}", title)
        out.append(
            f'          <li class="card" style="--body:{html.escape(s["body"])}">'
            f'<a href="{WORKSHOP_PLAZA}" target="_blank" rel="noopener">'
            f'<img src="{d["base"]}assets/skins/{s["id"]}.webp" width="{s["w"]}" height="{s["h"]}" alt="{html.escape(alt)}" loading="lazy" decoding="async" />'
            f'<span class="card-cap"><span class="card-t">{html.escape(title)}</span>'
            f'<span class="card-a">{html.escape(s["author"])}</span>{tag}</span></a></li>'
        )
    return "\n".join(out)


def subset_display_font():
    """Cut ZCOOL KuaiLe down to the glyphs the Chinese headlines use (about 20 KB instead of 1.5 MB)."""
    src = HERE / "fonts" / "ZCOOLKuaiLe-Regular.ttf"
    dst = ROOT / "homepage" / "assets" / "fonts" / "zcool-kuaile-subset.woff2"
    text = set("0123456789")
    for code, *_ in LANGS:
        d = json.loads((HERE / f"{code}.json").read_text(encoding="utf-8"))
        for k in DISPLAY_KEYS:
            text.update(ch for ch in strip_tags(d[k]) if ord(ch) > 0x2E7F)
        text.update(ch for ch in d["js"]["dl_for"] if ord(ch) > 0x2E7F)
    try:
        from fontTools import subset
    except ImportError:
        if dst.exists():
            print("fontTools missing; keeping the existing display-font subset")
            return
        sys.exit("pip install fonttools brotli  (needed once to subset the Chinese display font)")
    opts = subset.Options()
    opts.flavor = "woff2"
    opts.layout_features = ["*"]
    font = subset.load_font(str(src), opts)
    sub = subset.Subsetter(opts)
    sub.populate(text="".join(sorted(text)))
    sub.subset(font)
    dst.parent.mkdir(parents=True, exist_ok=True)
    subset.save_font(font, str(dst), opts)
    print(f"wrote {dst.relative_to(ROOT)} ({dst.stat().st_size // 1024} KB, {len(text)} glyphs)")


def jsonld(lang, d, v):
    site_langs = [hreflang for _, hreflang, *_ in LANGS]
    graph = [
        {
            "@type": "Person", "@id": "https://kurocat.cc/#creator", "name": "chanke17",
            "url": "https://github.com/chanke17",
            "sameAs": ["https://github.com/chanke17", "https://github.com/chanke17/KuroCat"],
        },
        {
            "@type": "WebSite", "@id": "https://kurocat.cc/#website", "name": "KuroCat",
            "alternateName": ["KuroCat 官网", "KuroCat 桌宠", "KuroCat Desktop Pet", "KuroCat настольный кот", "Kuro Cat"],
            "url": "https://kurocat.cc/", "inLanguage": site_langs,
            "publisher": {"@id": "https://kurocat.cc/#creator"},
        },
        {
            "@type": "WebPage", "@id": f"{d['canonical']}#webpage", "url": d["canonical"],
            "name": d["meta_title"], "description": d["meta_desc"],
            "inLanguage": d["html_lang"],
            "isPartOf": {"@id": "https://kurocat.cc/#website"},
            "about": {"@id": "https://kurocat.cc/#software"},
            "primaryImageOfPage": {"@type": "ImageObject", "url": d["og_image"], "width": 1200, "height": 630},
            "dateModified": v["date"],
        },
        {
            "@type": "SoftwareApplication", "@id": "https://kurocat.cc/#software", "name": "KuroCat",
            "alternateName": ["Kuro Cat", "KuroCat 桌面萌猫", "KuroCat Desktop Cat Pet", "KuroCat настольный кот"],
            "applicationCategory": "UtilitiesApplication",
            "operatingSystem": "macOS 11+, Windows 7 SP1, Windows 8, Windows 10, Windows 11, Linux, UnionTech UOS 20, Kylin V10",
            "softwareVersion": v["version"],
            "dateModified": v["date"],
            "fileSize": v["win_size"].replace(" ", ""),
            "license": "https://opensource.org/licenses/MIT",
            "isAccessibleForFree": True,
            "offers": {"@type": "Offer", "price": "0", "priceCurrency": PRICE_CURRENCY[lang]},
            "url": d["canonical"],
            "downloadUrl": GITHUB_RELEASES if lang == "ru" else v["mirror"],
            "installUrl": "https://github.com/chanke17/KuroCat/releases/latest",
            "codeRepository": "https://github.com/chanke17/KuroCat",
            "sameAs": ["https://github.com/chanke17/KuroCat", "https://workshop.kurocat.cc/"],
            "image": d["og_image"],
            "screenshot": [
                "https://kurocat.cc/assets/preview_siamese.jpg",
                "https://kurocat.cc/assets/preview_black.jpg",
                "https://kurocat.cc/assets/preview_orangeWhite.jpg",
            ],
            "featureList": [strip_tags(d[k]) for k in ("s1_t", "s2_t", "s3_t", "s4_t", "modes_h", "s5_t", "skins_h")],
            "description": d["meta_desc"],
            "inLanguage": d["html_lang"],
            "author": {"@id": "https://kurocat.cc/#creator"},
            "publisher": {"@id": "https://kurocat.cc/#creator"},
        },
        {
            "@type": "FAQPage",
            "inLanguage": d["html_lang"],
            "mainEntity": [
                {"@type": "Question", "name": q, "acceptedAnswer": {"@type": "Answer", "text": a}}
                for q, a in d["faq"]
            ],
        },
    ]
    text = json.dumps({"@context": "https://schema.org", "@graph": graph}, ensure_ascii=False, indent=2)
    return text.replace("</", "<\\/")


def hreflang_links():
    """One <link rel="alternate"> per language plus x-default, which points at the Chinese page."""
    out = [f'  <link rel="alternate" hreflang="{hreflang}" href="{SITE}{path}" />' for _, hreflang, path, _, _ in LANGS]
    out.append(f'  <link rel="alternate" hreflang="x-default" href="{SITE}/" />')
    return "\n".join(out)


def og_locale_alts(lang):
    return "\n  ".join(
        f'<meta property="og:locale:alternate" content="{locale}" />'
        for code, locale in OG_LOCALES.items() if code != lang
    )


def lang_pills(lang):
    """The header's language switcher: one pill for each of the other languages."""
    return "".join(
        f'<a class="pill pill-cream pill-lang" href="{path}" hreflang="{hreflang}" lang="{hreflang}">{short}</a>'
        for code, hreflang, path, short, _ in LANGS if code != lang
    )


def lang_links(lang):
    """The footer's language switcher."""
    links = [
        f'<a href="{path}" hreflang="{hreflang}" lang="{hreflang}">{long}</a>'
        for code, hreflang, path, _, long in LANGS if code != lang
    ]
    return f'<span class="foot-langs">{"".join(links)}</span>'


def font_preloads(lang, d):
    """Preload only the display fonts the page's headlines are set in."""
    fonts = ["shantell-sans-800-ru.woff2"] if lang == "ru" else ["sour-gummy-900-latin.woff2"]
    if lang == "zh":
        fonts.append("zcool-kuaile-subset.woff2")
    return "\n  ".join(
        f'<link rel="preload" href="{d["base"]}assets/fonts/{name}" as="font" type="font/woff2" crossorigin />'
        for name in fonts
    )


def render(lang):
    d = json.loads((HERE / f"{lang}.json").read_text(encoding="utf-8"))
    rel = json.loads((HERE / "release.json").read_text(encoding="utf-8"))
    v = release_values(rel)
    if lang == "ru":
        # The mirror is a China CDN. On the Russian page the main download buttons lead to GitHub
        # Releases and the secondary links to the mirror, so the two targets swap template slots.
        for short in ASSET_KEYS:
            v[f"{short}_cn"], v[f"{short}_gh"] = v[f"{short}_gh"], v[f"{short}_cn"]
    values = {**v, **{k: val for k, val in d.items() if isinstance(val, str)}}
    if lang == "zh":
        # Headlines keep words whole (word-break: keep-all); let them wrap after each comma.
        for k in DISPLAY_KEYS:
            if k == "ribbon":  # SVG text, no <wbr> there
                continue
            values[k] = values[k].replace("，", "，<wbr>")
    values["@faq_html"] = faq_html(d["faq"])
    values["@font_preloads"] = font_preloads(lang, d)
    values["@hreflang_links"] = hreflang_links()
    values["@og_locale_alts"] = og_locale_alts(lang)
    values["@lang_pills"] = lang_pills(lang)
    values["@lang_links"] = lang_links(lang)
    skins = skins_manifest()
    values["@wall_html"] = wall_html(lang, d, skins)
    values["wall_sub"] = d["wall_sub"].replace("{n}", str(len(skins)))
    values["@jsonld"] = jsonld(lang, d, v)
    values["@i18n_js"] = json.dumps(d["js"], ensure_ascii=False).replace("</", "<\\/")

    tpl = (HERE / "template.html").read_text(encoding="utf-8")
    missing = set()

    def sub(m):
        key = m.group(1)
        if key not in values:
            missing.add(key)
            return m.group(0)
        return values[key]

    page = re.sub(r"\{\{\s*(@?[\w.]+)\s*\}\}", sub, tpl)
    if missing:
        sys.exit(f"[{lang}] missing keys: {', '.join(sorted(missing))}")
    OUT[lang].parent.mkdir(parents=True, exist_ok=True)
    OUT[lang].write_bytes(page.encode("utf-8"))  # bytes, not text: LF line endings on Windows as on macOS / Linux
    print(f"wrote {OUT[lang].relative_to(ROOT)} ({len(page) // 1024} KB)")


if __name__ == "__main__":
    subset_display_font()
    for code, *_ in LANGS:
        render(code)
