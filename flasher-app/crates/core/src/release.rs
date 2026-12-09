//! The discfw image of a release channel on GitHub: a `*.squashfs` asset listed in the release's `sha256sums.txt`.

use std::fs;
use std::path::{Path, PathBuf};

use serde_json::Value;

use crate::{Error, Reporter, Result, cache};

pub const REPO: &str = match option_env!("DISCFW_REPO") {
    Some(r) => r,
    None => "olegantonyan/discfw",
};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Channel {
    Stable,
    Nightly,
}

impl Channel {
    pub fn name(self) -> &'static str {
        match self {
            Channel::Stable => "stable",
            Channel::Nightly => "nightly",
        }
    }

    fn url(self) -> String {
        match self {
            Channel::Stable => format!("https://api.github.com/repos/{REPO}/releases/latest"),
            Channel::Nightly => format!("https://api.github.com/repos/{REPO}/releases/tags/nightly"),
        }
    }

    fn missing(self) -> &'static str {
        match self {
            Channel::Stable => "No stable discfw release yet. Choose Nightly, or an image file.",
            Channel::Nightly => "The nightly release is being rebuilt. Try again in a minute.",
        }
    }
}

#[derive(Debug, Clone)]
pub struct Release {
    pub channel: Channel,
    pub name: String,
    pub tag: String,
    pub published: String,
    pub asset: String,
    pub url: String,
    pub size: u64,
    pub sha256: String,
}

fn assets(release: &Value) -> Vec<Value> {
    release["assets"].as_array().cloned().unwrap_or_default()
}

fn url_of(assets: &[Value], name: &str) -> Option<String> {
    assets.iter().find(|a| a["name"].as_str() == Some(name)).and_then(|a| a["browser_download_url"].as_str()).map(str::to_string)
}

/// The image of one release: its first `.squashfs` asset that `sums` (the release's sha256sums.txt) lists.
pub fn pick(release: &Value, sums: &str, channel: Channel) -> Option<Release> {
    assets(release).iter().find_map(|a| {
        let name = a["name"].as_str()?;
        if !name.ends_with(".squashfs") {
            return None;
        }
        let sha = sums.lines().find_map(|l| {
            let mut it = l.split_whitespace();
            let (h, n) = (it.next()?, it.next()?);
            (n.trim_start_matches('*') == name && h.len() == 64).then(|| h.to_ascii_lowercase())
        })?;
        let tag = release["tag_name"].as_str().unwrap_or("").to_string();
        Some(Release {
            channel,
            name: release["name"].as_str().filter(|n| !n.is_empty()).unwrap_or(&tag).to_string(),
            tag,
            published: release["published_at"].as_str().unwrap_or("").get(..10).unwrap_or("").to_string(),
            asset: name.to_string(),
            url: a["browser_download_url"].as_str().unwrap_or("").to_string(),
            size: a["size"].as_u64().unwrap_or(0),
            sha256: sha,
        })
    })
}

pub fn latest(channel: Channel) -> Result<Release> {
    let missing = || Error::Net(channel.missing().into());
    let r = cache::get_json(&channel.url())?.ok_or_else(missing)?;
    let sums_url = url_of(&assets(&r), "sha256sums.txt").ok_or_else(missing)?;
    pick(&r, &cache::get_text(&sums_url)?, channel).ok_or_else(missing)
}

/// Downloads the image into the channel's cache folder and removes other discfw images there.
pub fn download(r: &Release, rep: &Reporter) -> Result<PathBuf> {
    let dir = cache::dir().join(r.channel.name());
    let path = cache::fetch(&dir, &r.url, &r.asset, &r.sha256, rep)?;
    prune(&dir, &r.asset);
    prune(&cache::dir(), "");
    Ok(path)
}

fn prune(dir: &Path, keep: &str) {
    for e in fs::read_dir(dir).into_iter().flatten().flatten() {
        let name = e.file_name().to_string_lossy().into_owned();
        if name != keep && name.starts_with("discfw-") && name.ends_with(".squashfs") {
            let _ = fs::remove_file(e.path());
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const SHA: &str = "4f1c0d9e2b7a6c5d4e3f2a1b0c9d8e7f6a5b4c3d2e1f0a9b8c7d6e5f4a3b2c1d";

    fn nightly() -> Value {
        serde_json::json!({
            "tag_name": "nightly",
            "prerelease": true,
            "published_at": "2026-12-03T18:00:00Z",
            "assets": [
                {"name": "discfw-flasher-linux-x86_64.tar.gz", "browser_download_url": "https://x/f.tar.gz", "size": 1},
                {"name": "discfw-20261202-0000000.squashfs", "browser_download_url": "https://x/old.squashfs", "size": 2},
                {"name": "discfw-20261203-abc1234.squashfs", "browser_download_url": "https://x/new.squashfs", "size": 23000000},
                {"name": "sha256sums.txt", "browser_download_url": "https://x/sha256sums.txt", "size": 3}
            ]
        })
    }

    #[test]
    fn picks_the_listed_image() {
        let sums = format!("{}  discfw-flasher-linux-x86_64.tar.gz\n{}  discfw-20261203-abc1234.squashfs\n", "0".repeat(64), SHA.to_uppercase());
        let r = pick(&nightly(), &sums, Channel::Nightly).unwrap();
        assert_eq!(r.tag, "nightly");
        assert_eq!(r.name, "nightly");
        assert_eq!(r.channel, Channel::Nightly);
        assert_eq!(r.published, "2026-12-03");
        assert_eq!(r.asset, "discfw-20261203-abc1234.squashfs");
        assert_eq!(r.url, "https://x/new.squashfs");
        assert_eq!(r.size, 23000000);
        assert_eq!(r.sha256, SHA);
    }

    #[test]
    fn binary_mode_sums_line() {
        let r = pick(&nightly(), &format!("{SHA} *discfw-20261203-abc1234.squashfs\n"), Channel::Nightly).unwrap();
        assert_eq!(r.asset, "discfw-20261203-abc1234.squashfs");
    }

    #[test]
    fn no_image_without_a_listed_hash() {
        assert!(pick(&nightly(), &format!("{SHA}  discfw-flasher-linux-x86_64.tar.gz\n"), Channel::Nightly).is_none());
        assert!(pick(&nightly(), &format!("{}  discfw-20261203-abc1234.squashfs\n", &SHA[..63]), Channel::Nightly).is_none());
    }

    #[test]
    fn stable_release() {
        let rel = serde_json::json!({
            "tag_name": "1.0.0",
            "name": "discfw 1.0.0",
            "published_at": "2026-12-10T12:00:00Z",
            "assets": [{"name": "discfw-1.0.0.squashfs", "browser_download_url": "https://x/1.0.0.squashfs", "size": 4}]
        });
        let r = pick(&rel, &format!("{SHA}  discfw-1.0.0.squashfs\n"), Channel::Stable).unwrap();
        assert_eq!((r.name.as_str(), r.tag.as_str(), r.asset.as_str()), ("discfw 1.0.0", "1.0.0", "discfw-1.0.0.squashfs"));
        assert!(Channel::Stable.url().ends_with("/releases/latest"));
        assert!(Channel::Nightly.url().ends_with("/releases/tags/nightly"));
    }

    #[test]
    fn prunes_other_images_only() {
        let dir = std::env::temp_dir().join(format!("discfw-prune-{}", std::process::id()));
        fs::create_dir_all(&dir).unwrap();
        for f in ["discfw-1.0.0.squashfs", "discfw-0.9.0.squashfs", "discfw-flasher.zip", "stock.bin"] {
            fs::write(dir.join(f), b"x").unwrap();
        }
        prune(&dir, "discfw-1.0.0.squashfs");
        let mut left: Vec<_> = fs::read_dir(&dir).unwrap().flatten().map(|e| e.file_name().to_string_lossy().into_owned()).collect();
        left.sort();
        fs::remove_dir_all(&dir).unwrap();
        assert_eq!(left, ["discfw-1.0.0.squashfs", "discfw-flasher.zip", "stock.bin"]);
    }
}
