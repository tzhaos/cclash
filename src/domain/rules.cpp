#include "cclash/domain/rules.hpp"

#include <array>
#include <cctype>
#include <charconv>
#include <format>

#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"

namespace cclash::domain {

namespace {

// ============================================================================
// DRY Single-Source-of-Truth Rule Specifications for All 28 Atomic Packs
// ============================================================================

constexpr std::array<BuiltinRuleEntry, 8> kEntriesLanPrivate = {{
    {"DOMAIN-SUFFIX", "corp", false, false},
    {"DOMAIN-SUFFIX", "intra", false, false},
    {"DOMAIN-SUFFIX", "lan", false, false},
    {"DOMAIN-SUFFIX", "local", false, false},
    {"DOMAIN-SUFFIX", "internal", false, false},
    {"DOMAIN-SUFFIX", "home.arpa", false, false},
    {"GEOSITE", "private", false, false},
    {"GEOIP", "private", false, true},
}};

constexpr std::array<BuiltinRuleEntry, 8> kEntriesMeshVpn = {{
    {"PROCESS-NAME", "tailscaled.exe", false, false},
    {"PROCESS-NAME", "tailscale-ipn.exe", false, false},
    {"PROCESS-NAME", "zerotier-one_x64.exe", false, false},
    {"PROCESS-NAME", "easytier-core.exe", false, false},
    {"DOMAIN-SUFFIX", "ts.net", false, false},
    {"GEOSITE", "tailscale", false, false},
    {"IP-CIDR", "100.64.0.0/10", false, true},
    {"IP-CIDR6", "fd7a:115c:a1e0::/48", false, true},
}};

constexpr std::array<BuiltinRuleEntry, 12> kEntriesTencent = {{
    {"PROCESS-NAME", "WeChat.exe", false, false},
    {"PROCESS-NAME", "Weixin.exe", false, false},
    {"PROCESS-NAME", "WeChatAppEx.exe", false, false},
    {"PROCESS-NAME", "WXWork.exe", false, false},
    {"PROCESS-NAME", "QQ.exe", false, false},
    {"PROCESS-NAME", "TIM.exe", false, false},
    {"PROCESS-NAME", "wemeetapp.exe", false, false},
    {"PROCESS-NAME", "voovmeeting.exe", false, false},
    {"PROCESS-NAME", "QQMusic.exe", false, false},
    {"GEOSITE", "tencent-tme", false, false},
    {"GEOSITE", "tencent-dev", false, false},
    {"GEOSITE", "tencent", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 9> kEntriesCnCollab = {{
    {"PROCESS-NAME", "Feishu.exe", false, false},
    {"PROCESS-NAME", "Lark.exe", false, false},
    {"PROCESS-NAME", "DingTalk.exe", false, false},
    {"PROCESS-NAME", "wps.exe", false, false},
    {"GEOSITE", "feishu", false, false},
    {"GEOSITE", "dingtalk", false, false},
    {"GEOSITE", "wps", false, false},
    {"GEOSITE", "category-collaborate-cn", false, false},
    {"GEOSITE", "category-documents-cn", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 9> kEntriesCnFinance = {{
    {"PROCESS-NAME", "AliWorkbench.exe", false, false},
    {"GEOSITE", "category-bank-cn", false, false},
    {"GEOSITE", "category-securities-cn", false, false},
    {"GEOSITE", "unionpay", false, false},
    {"DOMAIN-SUFFIX", "alipay.com", false, false},
    {"DOMAIN-SUFFIX", "taobao.com", false, false},
    {"DOMAIN-SUFFIX", "tmall.com", false, false},
    {"GEOSITE", "jd", false, false},
    {"GEOSITE", "pinduoduo", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 7> kEntriesMsCdn = {{
    {"GEOSITE", "win-update", false, false},
    {"DOMAIN-SUFFIX", "delivery.mp.microsoft.com", false, false},
    {"DOMAIN-SUFFIX", "windowsupdate.com", false, false},
    {"DOMAIN-SUFFIX", "officecdn.microsoft.com", false, false},
    {"DOMAIN", "download.visualstudio.microsoft.com", false, false},
    {"DOMAIN", "vscode.download.prss.microsoft.com", false, false},
    {"GEOSITE", "microsoft@cn", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 7> kEntriesMicrosoft = {{
    {"DOMAIN-SUFFIX", "login.live.com", false, false},
    {"DOMAIN-SUFFIX", "live.com", false, false},
    {"DOMAIN-SUFFIX", "microsoftonline.com", false, false},
    {"DOMAIN-SUFFIX", "msauth.net", false, false},
    {"GEOSITE", "bing", false, false},
    {"GEOSITE", "xbox", false, false},
    {"GEOSITE", "microsoft", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 5> kEntriesOneDrive = {{
    {"PROCESS-NAME", "OneDrive.exe", false, false},
    {"GEOSITE", "onedrive", false, false},
    {"DOMAIN-SUFFIX", "onedrive.live.com", false, false},
    {"DOMAIN-SUFFIX", "sharepoint.com", false, false},
    {"DOMAIN-SUFFIX", "1drv.ms", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 8> kEntriesApple = {{
    {"GEOSITE", "apple-update", true, false},
    {"GEOSITE", "apple-pki", true, false},
    {"PROCESS-NAME", "iCloudServices.exe", false, false},
    {"PROCESS-NAME", "iCloudDrive.exe", false, false},
    {"GEOSITE", "icloud", false, false},
    {"GEOSITE", "apple-music", false, false},
    {"GEOSITE", "apple-tvplus", false, false},
    {"GEOSITE", "apple", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 17> kEntriesGameDl = {{
    {"DOMAIN-SUFFIX", "steamcontent.com", false, false},
    {"DOMAIN-SUFFIX", "steamusercontent.com", false, false},
    {"DOMAIN-SUFFIX", "steamcdn-a.akamaihd.net", false, false},
    {"DOMAIN-SUFFIX", "steampipe.akamaized.net", false, false},
    {"DOMAIN-SUFFIX", "steamserver.net", false, false},
    {"DOMAIN-SUFFIX", "cm.steampowered.com", false, false},
    {"DOMAIN-SUFFIX", "clngaa.com", false, false},
    {"DOMAIN-SUFFIX", "bscstorage.net", false, false},
    {"DOMAIN-SUFFIX", "eccdnx.com", false, false},
    {"DOMAIN-SUFFIX", "pinyuncloud.com", false, false},
    {"DOMAIN-SUFFIX", "ksyna.com", false, false},
    {"GEOSITE", "steam@cn", false, false},
    {"GEOSITE", "epicgames@cn", false, false},
    {"GEOSITE", "gog@cn", false, false},
    {"GEOSITE", "xbox@cn", false, false},
    {"GEOSITE", "nintendo@cn", false, false},
    {"GEOSITE", "category-game-platforms-download", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 14> kEntriesSteam = {{
    {"DOMAIN-SUFFIX", "steamcommunity.com", false, false},
    {"DOMAIN-SUFFIX", "steampowered.com", false, false},
    {"DOMAIN-SUFFIX", "steamstatic.com", false, false},
    {"DOMAIN-SUFFIX", "steam-chat.com", false, false},
    {"DOMAIN", "steamuserimages-a.akamaihd.net", false, false},
    {"DOMAIN", "steamcommunity-a.akamaihd.net", false, false},
    {"DOMAIN", "steamstore-a.akamaihd.net", false, false},
    {"GEOSITE", "steam", false, false},
    {"GEOSITE", "epicgames", false, false},
    {"GEOSITE", "ea", false, false},
    {"GEOSITE", "origin", false, false},
    {"GEOSITE", "blizzard", false, false},
    {"GEOSITE", "ubisoft", false, false},
    {"GEOSITE", "gog", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 12> kEntriesWeGame = {{
    {"PROCESS-NAME", "wegame.exe", false, false},
    {"PROCESS-NAME", "tgp_daemon.exe", false, false},
    {"PROCESS-NAME", "rail.exe", false, false},
    {"PROCESS-NAME", "TenioDL.exe", false, false},
    {"PROCESS-NAME", "cross_proxy.exe", false, false},
    {"PROCESS-NAME", "qbclient.exe", false, false},
    {"PROCESS-NAME", "LeagueClient.exe", false, false},
    {"PROCESS-NAME", "LeagueClientUx.exe", false, false},
    {"DOMAIN-SUFFIX", "wegame.com", false, false},
    {"DOMAIN-SUFFIX", "wegame.com.cn", false, false},
    {"GEOSITE", "tencent-games", false, false},
    {"GEOSITE", "riot@cn", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 23> kEntriesGameBooster = {{
    {"PROCESS-NAME", "uu.exe", false, false},
    {"PROCESS-NAME", "uu_ball.exe", false, false},
    {"PROCESS-NAME", "uu_net_helper.exe", false, false},
    {"PROCESS-NAME", "UuGameBooster.exe", false, false},
    {"PROCESS-NAME", "GameViewer.exe", false, false},
    {"PROCESS-NAME", "GameViewerServer.exe", false, false},
    {"PROCESS-NAME", "GameViewerHealthd.exe", false, false},
    {"PROCESS-NAME", "GameViewerHealth.exe", false, false},
    {"PROCESS-NAME", "uuycmgr.exe", false, false},
    {"PROCESS-NAME", "uuyc-cli.exe", false, false},
    {"PROCESS-NAME", "uuremote.exe", false, false},
    {"PROCESS-NAME", "leigod.exe", false, false},
    {"PROCESS-NAME", "Qiyou.exe", false, false},
    {"PROCESS-NAME", "xunyou.exe", false, false},
    {"PROCESS-NAME", "Steam++.exe", false, false},
    {"PROCESS-NAME", "WattToolkit.exe", false, false},
    {"DOMAIN-SUFFIX", "uuyc.163.com", false, false},
    {"DOMAIN-SUFFIX", "uu.163.com", false, false},
    {"DOMAIN-SUFFIX", "gameviewer.cn", false, false},
    {"DOMAIN-SUFFIX", "gameviewer.163.com", false, false},
    {"DOMAIN-KEYWORD", "gameviewer", false, false},
    {"DOMAIN-KEYWORD", "uuyc", false, false},
    {"GEOSITE", "category-game-accelerator-cn", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 11> kEntriesScholarCn = {{
    {"GEOSITE", "category-scholar-cn", false, false},
    {"GEOSITE", "cnki", false, false},
    {"GEOSITE", "wanfang", false, false},
    {"GEOSITE", "chaoxing", false, false},
    {"GEOSITE", "yuketang", false, false},
    {"GEOSITE", "category-education-cn", false, false},
    {"DOMAIN-SUFFIX", "edu.cn", false, false},
    {"DOMAIN-SUFFIX", "ac.cn", false, false},
    {"DOMAIN-SUFFIX", "cas.cn", false, false},
    {"DOMAIN-SUFFIX", "carsi.edu.cn", false, false},
    {"DOMAIN-SUFFIX", "ablesci.com", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 35> kEntriesScholarPub = {{
    {"GEOSITE", "ieee", false, false},
    {"GEOSITE", "elsevier", false, false},
    {"GEOSITE", "sciencedirect", false, false},
    {"GEOSITE", "springer", false, false},
    {"GEOSITE", "taylorfrancis", false, false},
    {"GEOSITE", "clarivate", false, false},
    {"GEOSITE", "proquest", false, false},
    {"GEOSITE", "oup", false, false},
    {"GEOSITE", "cambridge", false, false},
    {"GEOSITE", "apa", false, false},
    {"GEOSITE", "doi", false, false},
    {"DOMAIN-SUFFIX", "nature.com", false, false},
    {"DOMAIN-SUFFIX", "science.org", false, false},
    {"DOMAIN-SUFFIX", "wiley.com", false, false},
    {"DOMAIN-SUFFIX", "acm.org", false, false},
    {"DOMAIN-SUFFIX", "jstor.org", false, false},
    {"DOMAIN-SUFFIX", "pnas.org", false, false},
    {"DOMAIN-SUFFIX", "aps.org", false, false},
    {"DOMAIN-SUFFIX", "aip.org", false, false},
    {"DOMAIN-SUFFIX", "rsc.org", false, false},
    {"DOMAIN-SUFFIX", "acs.org", false, false},
    {"DOMAIN-SUFFIX", "mdpi.com", false, false},
    {"DOMAIN-SUFFIX", "frontiersin.org", false, false},
    {"DOMAIN-SUFFIX", "plos.org", false, false},
    {"DOMAIN-SUFFIX", "cell.com", false, false},
    {"DOMAIN-SUFFIX", "thelancet.com", false, false},
    {"DOMAIN-SUFFIX", "nejm.org", false, false},
    {"DOMAIN-SUFFIX", "bmj.com", false, false},
    {"DOMAIN-SUFFIX", "iop.org", false, false},
    {"DOMAIN-SUFFIX", "optica.org", false, false},
    {"DOMAIN-SUFFIX", "spiedigitallibrary.org", false, false},
    {"DOMAIN-SUFFIX", "siam.org", false, false},
    {"DOMAIN-SUFFIX", "ams.org", false, false},
    {"DOMAIN-SUFFIX", "annualreviews.org", false, false},
    {"DOMAIN-SUFFIX", "sagepub.com", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 24> kEntriesScholarGlobal = {{
    {"DOMAIN-SUFFIX", "hf-mirror.com", true, false},
    {"GEOSITE", "google-scholar", false, false},
    {"DOMAIN-SUFFIX", "arxiv.org", false, false},
    {"DOMAIN-SUFFIX", "overleaf.com", false, false},
    {"DOMAIN-SUFFIX", "sharelatex.com", false, false},
    {"GEOSITE", "zotero", false, false},
    {"DOMAIN-SUFFIX", "semanticscholar.org", false, false},
    {"DOMAIN-SUFFIX", "researchgate.net", false, false},
    {"DOMAIN-SUFFIX", "orcid.org", false, false},
    {"DOMAIN-SUFFIX", "crossref.org", false, false},
    {"DOMAIN-SUFFIX", "dblp.org", false, false},
    {"DOMAIN-SUFFIX", "openreview.net", false, false},
    {"DOMAIN-SUFFIX", "aclanthology.org", false, false},
    {"DOMAIN-SUFFIX", "ncbi.nlm.nih.gov", false, false},
    {"DOMAIN-SUFFIX", "biorxiv.org", false, false},
    {"DOMAIN-SUFFIX", "medrxiv.org", false, false},
    {"DOMAIN-SUFFIX", "ssrn.com", false, false},
    {"GEOSITE", "huggingface", false, false},
    {"GEOSITE", "kaggle", false, false},
    {"GEOSITE", "sci-hub", false, false},
    {"GEOSITE", "annas-archive", false, false},
    {"GEOSITE", "libgen", false, false},
    {"GEOSITE", "wikimedia", false, false},
    {"GEOSITE", "category-scholar-!cn", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 9> kEntriesGithub = {{
    {"PROCESS-NAME", "gh.exe", false, false},
    {"GEOSITE", "github", false, false},
    {"GEOSITE", "github1s", false, false},
    {"GEOSITE", "gitlab", false, false},
    {"DOMAIN-SUFFIX", "ghcr.io", false, false},
    {"IP-CIDR", "140.82.112.0/20", false, true},
    {"IP-CIDR", "192.30.252.0/22", false, true},
    {"IP-CIDR", "185.199.108.0/22", false, true},
    {"IP-CIDR", "20.205.243.160/28", false, true},
}};

constexpr std::array<BuiltinRuleEntry, 5> kEntriesContainers = {{
    {"GEOSITE", "docker", false, false},
    {"GEOSITE", "category-container", false, false},
    {"DOMAIN-SUFFIX", "quay.io", false, false},
    {"DOMAIN-SUFFIX", "gcr.io", false, false},
    {"DOMAIN-SUFFIX", "registry.k8s.io", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 17> kEntriesDevTools = {{
    {"GEOSITE", "gitee", true, false},
    {"DOMAIN-SUFFIX", "gitcode.com", true, false},
    {"DOMAIN-SUFFIX", "npmmirror.com", true, false},
    {"DOMAIN-SUFFIX", "tuna.tsinghua.edu.cn", true, false},
    {"DOMAIN-SUFFIX", "mirrors.ustc.edu.cn", true, false},
    {"DOMAIN-SUFFIX", "mirrors.aliyun.com", true, false},
    {"DOMAIN-SUFFIX", "mirrors.cloud.tencent.com", true, false},
    {"GEOSITE", "jetbrains@cn", true, false},
    {"GEOSITE", "npmjs", false, false},
    {"GEOSITE", "python", false, false},
    {"GEOSITE", "rust", false, false},
    {"GEOSITE", "golang", false, false},
    {"GEOSITE", "homebrew", false, false},
    {"GEOSITE", "jetbrains", false, false},
    {"DOMAIN", "marketplace.visualstudio.com", false, false},
    {"GEOSITE", "vercel", false, false},
    {"GEOSITE", "stackexchange", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 24> kEntriesAiCli = {{
    {"PROCESS-NAME", "claude.exe", false, false},
    {"PROCESS-NAME", "codex.exe", false, false},
    {"PROCESS-NAME", "Antigravity.exe", false, false},
    {"PROCESS-NAME", "language_server.exe", false, false},
    {"PROCESS-NAME", "language_server_windows_x64.exe", false, false},
    {"DOMAIN-SUFFIX", "anthropic.com", false, false},
    {"DOMAIN-SUFFIX", "claude.ai", false, false},
    {"DOMAIN-SUFFIX", "openrouter.ai", false, false},
    {"DOMAIN-SUFFIX", "cloudcode-pa.googleapis.com", false, false},
    {"DOMAIN-SUFFIX", "antigravity-unleash.goog", false, false},
    {"DOMAIN-SUFFIX", "antigravity.google", false, false},
    {"DOMAIN-SUFFIX", "generativelanguage.googleapis.com", false, false},
    {"GEOSITE", "anthropic", false, false},
    {"GEOSITE", "openai", false, false},
    {"GEOSITE", "google-gemini", false, false},
    {"GEOSITE", "google-deepmind", false, false},
    {"GEOSITE", "cursor", false, false},
    {"GEOSITE", "windsurf", false, false},
    {"GEOSITE", "perplexity", false, false},
    {"GEOSITE", "xai", false, false},
    {"GEOSITE", "groq", false, false},
    {"GEOSITE", "github-copilot", false, false},
    {"GEOSITE", "jetbrains-ai", false, false},
    {"GEOSITE", "category-ai-!cn", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 9> kEntriesAiCn = {{
    {"GEOSITE", "category-ai-cn", false, false},
    {"GEOSITE", "deepseek", false, false},
    {"GEOSITE", "doubao", false, false},
    {"DOMAIN-SUFFIX", "moonshot.cn", false, false},
    {"DOMAIN-SUFFIX", "siliconflow.cn", false, false},
    {"DOMAIN-SUFFIX", "minimaxi.com", false, false},
    {"DOMAIN-SUFFIX", "zhipuai.cn", false, false},
    {"DOMAIN-SUFFIX", "bigmodel.cn", false, false},
    {"DOMAIN-SUFFIX", "dashscope.aliyuncs.com", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 5> kEntriesGoogle = {{
    {"GEOSITE", "google", false, false},
    {"GEOSITE", "googlefcm", false, false},
    {"GEOIP", "google", false, true},
    {"IP-CIDR", "8.8.8.8/32", false, true},
    {"IP-CIDR", "8.8.4.4/32", false, true},
}};

constexpr std::array<BuiltinRuleEntry, 3> kEntriesTelegram = {{
    {"PROCESS-NAME", "Telegram.exe", false, false},
    {"GEOSITE", "telegram", false, false},
    {"GEOIP", "telegram", false, true},
}};

constexpr std::array<BuiltinRuleEntry, 12> kEntriesDiscordSocial = {{
    {"PROCESS-NAME", "Discord.exe", false, false},
    {"GEOSITE", "discord", false, false},
    {"GEOSITE", "x", false, false},
    {"GEOSITE", "twitter", false, false},
    {"GEOIP", "twitter", false, true},
    {"GEOSITE", "reddit", false, false},
    {"GEOSITE", "facebook", false, false},
    {"GEOIP", "facebook", false, true},
    {"GEOSITE", "instagram", false, false},
    {"GEOSITE", "whatsapp", false, false},
    {"GEOSITE", "signal", false, false},
    {"GEOSITE", "line", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 13> kEntriesCnMedia = {{
    {"PROCESS-NAME", "bilibili.exe", false, false},
    {"PROCESS-NAME", "cloudmusic.exe", false, false},
    {"PROCESS-NAME", "Douyin.exe", false, false},
    {"GEOSITE", "bilibili", false, false},
    {"GEOSITE", "bilibili-cdn", false, false},
    {"GEOIP", "bilibili", false, true},
    {"GEOSITE", "douyin", false, false},
    {"GEOSITE", "xiaohongshu", false, false},
    {"GEOSITE", "sina", false, false},
    {"GEOSITE", "iqiyi", false, false},
    {"GEOSITE", "youku", false, false},
    {"GEOSITE", "netease", false, false},
    {"GEOSITE", "mihoyo-cn", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 11> kEntriesStreaming = {{
    {"PROCESS-NAME", "Spotify.exe", false, false},
    {"GEOSITE", "youtube", false, false},
    {"GEOSITE", "netflix", false, false},
    {"GEOIP", "netflix", false, true},
    {"GEOSITE", "spotify", false, false},
    {"GEOSITE", "disney", false, false},
    {"GEOSITE", "twitch", false, false},
    {"GEOSITE", "tiktok", false, false},
    {"GEOSITE", "bahamut", false, false},
    {"GEOSITE", "primevideo", false, false},
    {"GEOSITE", "hbo", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 11> kEntriesCnNetdisk = {{
    {"PROCESS-NAME", "baidunetdisk.exe", false, false},
    {"PROCESS-NAME", "aDrive.exe", false, false},
    {"PROCESS-NAME", "aliyundrive.exe", false, false},
    {"PROCESS-NAME", "quark.exe", false, false},
    {"PROCESS-NAME", "115chrome.exe", false, false},
    {"PROCESS-NAME", "Thunder.exe", false, false},
    {"PROCESS-NAME", "DownloadSDKServer.exe", false, false},
    {"PROCESS-NAME", "IDMan.exe", false, false},
    {"GEOSITE", "category-netdisk-cn", false, false},
    {"GEOSITE", "115", false, false},
    {"GEOSITE", "xunlei", false, false},
}};

constexpr std::array<BuiltinRuleEntry, 8> kEntriesBtPt = {{
    {"PROCESS-NAME", "qbittorrent.exe", false, false},
    {"PROCESS-NAME", "transmission-qt.exe", false, false},
    {"PROCESS-NAME", "BitComet.exe", false, false},
    {"PROCESS-NAME", "uTorrent.exe", false, false},
    {"PROCESS-NAME", "Motrix.exe", false, false},
    {"GEOSITE", "category-pt", false, false},
    {"GEOSITE", "category-public-tracker", false, false},
    {"GEOSITE", "tracker", false, false},
}};

// Android package name mappings corresponding to Windows `.exe` PROCESS-NAME rules.
// Domain / GeoSite / GeoIP / IP-CIDR entries remain 100% single-source shared across platforms.
constexpr std::array<std::string_view, 2> kAndroidPkgsMeshVpn = {
    "com.tailscale.ipn",
    "com.zerotier.one",
};

constexpr std::array<std::string_view, 7> kAndroidPkgsTencent = {
    "com.tencent.mm",
    "com.tencent.mobileqq",
    "com.tencent.tim",
    "com.tencent.wework",
    "com.tencent.wemeet.app",
    "com.tencent.voov",
    "com.tencent.qqmusic",
};

constexpr std::array<std::string_view, 4> kAndroidPkgsCnCollab = {
    "com.ss.android.lark",
    "com.larksuite.suite",
    "com.alibaba.android.rimet",
    "cn.wps.moffice_eng",
};

constexpr std::array<std::string_view, 6> kAndroidPkgsCnFinance = {
    "com.eg.android.AlipayGphone",
    "com.taobao.taobao",
    "com.tmall.wireless",
    "com.jingdong.app.mall",
    "com.xunmeng.pinduoduo",
    "com.unionpay",
};

constexpr std::array<std::string_view, 1> kAndroidPkgsOneDrive = {
    "com.microsoft.skydrive",
};

constexpr std::array<std::string_view, 1> kAndroidPkgsApple = {
    "com.apple.android.music",
};

constexpr std::array<std::string_view, 3> kAndroidPkgsWeGame = {
    "com.tencent.qt.sns",
    "com.tencent.tmgp.sgame",
    "com.tencent.lolm",
};

constexpr std::array<std::string_view, 6> kAndroidPkgsGameBooster = {
    "com.netease.uu",
    "com.netease.uuremote",
    "com.netease.gameviewer",
    "com.leigod.booster",
    "cn.qiyou.accelerator",
    "com.xunyou.mobile",
};

constexpr std::array<std::string_view, 1> kAndroidPkgsGithub = {
    "com.github.android",
};

constexpr std::array<std::string_view, 3> kAndroidPkgsAiCli = {
    "com.anthropic.claude",
    "com.openai.chatgpt",
    "com.google.android.apps.bard",
};

constexpr std::array<std::string_view, 3> kAndroidPkgsTelegram = {
    "org.telegram.messenger",
    "org.telegram.messenger.web",
    "org.thunderdog.challegram",
};

constexpr std::array<std::string_view, 6> kAndroidPkgsDiscordSocial = {
    "com.discord",
    "com.twitter.android",
    "com.reddit.frontpage",
    "com.whatsapp",
    "org.thoughtcrime.securesms",
    "jp.naver.line.android",
};

constexpr std::array<std::string_view, 6> kAndroidPkgsCnMedia = {
    "tv.danmaku.bili",
    "com.netease.cloudmusic",
    "com.ss.android.ugc.aweme",
    "com.xingin.xhs",
    "com.qiyi.video",
    "com.youku.phone",
};

constexpr std::array<std::string_view, 5> kAndroidPkgsStreaming = {
    "com.spotify.music",
    "com.google.android.youtube",
    "com.netflix.mediaclient",
    "com.disney.disneyplus",
    "tv.twitch.android.app",
};

constexpr std::array<std::string_view, 5> kAndroidPkgsCnNetdisk = {
    "com.baidu.netdisk",
    "com.alicloud.databox",
    "com.quark.browser",
    "com.ylmf.androidclient",
    "com.xunlei.downloadprovider",
};

constexpr std::array<std::string_view, 2> kAndroidPkgsBtPt = {
    "com.delphicoder.flud",
    "org.proninyaroslav.libretorrent",
};

std::string_view legacy_parent_id_for(std::string_view new_id) noexcept {
    if (new_id == "lan_private" || new_id == "mesh_vpn") return "lan_mesh";
    if (new_id == "cn_collab" || new_id == "cn_finance" || new_id == "cn_media") return "cn_work_media";
    if (new_id == "cn_netdisk" || new_id == "bt_pt") return "cn_netdisk_pt";
    if (new_id == "wegame") return "tencent";
    if (new_id == "onedrive") return "microsoft";
    if (new_id == "containers") return "dev_tools";
    return {};
}

} // namespace

std::string CustomRule::to_clash_rule_line() const {
    const std::string rt = to_upper_ascii(trim_sv(rule_type));
    const std::string_view pay = trim_sv(payload);
    const std::string_view pol = trim_sv(policy);
    if ((rt == "IP-CIDR" || rt == "IP-CIDR6") && !icontains(pol, "no-resolve")) {
        return std::format("{},{},{},no-resolve", rt, pay, pol);
    }
    return std::format("{},{},{}", rt, pay, pol);
}

std::string default_windows_proxy_bypass() {
    return "localhost;127.*;10.*;172.16.*;172.17.*;172.18.*;172.19.*;172.20.*;172.21.*;172.22.*;172.23.*;172.24.*;172.25.*;172.26.*;172.27.*;172.28.*;172.29.*;172.30.*;172.31.*;192.168.*;*.uuyc.163.com;*.uu.163.com;*.gameviewer.cn;*.gameviewer.163.com;<local>";
}

std::vector<DnsUpstreamEntry> default_domestic_dns_upstreams() {
    return {
        DnsUpstreamEntry{"alidns", "阿里 DNS", "https://dns.alidns.com/dns-query", "DoH", true, true, true},
        DnsUpstreamEntry{"dnspod", "腾讯 DNSPod", "https://doh.pub/dns-query", "DoH", true, true, true},
        DnsUpstreamEntry{"volc", "火山引擎", "https://dns.volcengine.com/dns-query", "DoH", true, false, true},
        DnsUpstreamEntry{"ali_udp", "阿里公共", "223.5.5.5", "UDP", true, false, true},
        DnsUpstreamEntry{"114_udp", "114 公共", "114.114.114.114", "UDP", true, false, true},
    };
}

std::vector<DnsUpstreamEntry> default_overseas_dns_upstreams() {
    return {
        DnsUpstreamEntry{"cloudflare", "Cloudflare", "https://cloudflare-dns.com/dns-query", "DoH", false, true, true},
        DnsUpstreamEntry{"google", "Google", "https://dns.google/dns-query", "DoH", false, true, true},
        DnsUpstreamEntry{"adguard", "AdGuard", "https://dns.adguard-dns.com/dns-query", "DoH", false, false, true},
        DnsUpstreamEntry{"quad9", "Quad9", "https://dns.quad9.net/dns-query", "DoH", false, false, true},
        DnsUpstreamEntry{"opendns", "OpenDNS", "https://doh.opendns.com/dns-query", "DoH", false, false, true},
    };
}

std::vector<std::string> default_fake_ip_filters() {
    return {
        "+.lan",
        "+.local",
        "+.corp",
        "+.home.arpa",
        "+.ts.net",
        "+.msftconnecttest.com",
        "time.windows.com",
        "+.stun.*.*",
        "+.uuyc.163.com",
        "+.uu.163.com",
        "+.gameviewer.cn",
        "+.gameviewer.163.com",
        "+.turn.*.*",
    };
}

std::span<const BuiltinRulePackMeta> builtin_rule_packs() noexcept {
    // 28 atomic single-concept rule packs across 10 single-noun categories.
    // `synthesis_order` enforces conflict-free topological priority (Tier 2 -> Tier 6).
    static constexpr std::array<BuiltinRulePackMeta, 28> kPacks = {{
        // 1. Lan (2)
        {"lan_private", RulePackCategory::Lan, 10,
         "局域网", "Local LAN",
         "私有网段 / NAS / .local", "Private CIDR / NAS / .local",
         "lan local private nas intranet corp intra home.arpa", RulePackMode::Direct},
        {"mesh_vpn", RulePackCategory::Lan, 11,
         "异地组网", "Mesh VPN",
         "Tailscale / ZeroTier / 100.64", "Tailscale / ZeroTier / EasyTier",
         "tailscale zerotier easytier mesh vpn 100.64 ts.net", RulePackMode::Direct},

        // 2. Office (3)
        {"tencent", RulePackCategory::Office, 40,
         "腾讯通讯", "Tencent IM",
         "微信 / QQ / 腾讯会议 / 音乐", "WeChat / QQ / Meeting / Music",
         "wechat weixin qq tim wxwork wemeet voovmeeting qqmusic tencent", RulePackMode::Direct},
        {"cn_collab", RulePackCategory::Office, 42,
         "国内协作", "CN Collab",
         "飞书 / 钉钉 / WPS / 文档", "Feishu / DingTalk / WPS / Docs",
         "feishu lark dingtalk wps collaborate documents office", RulePackMode::Direct},
        {"cn_finance", RulePackCategory::Office, 43,
         "网银支付", "CN Finance",
         "支付宝 / 银联 / 网银 / 电商", "Alipay / UnionPay / Banks / Shopping",
         "alipay bank unionpay securities taobao tmall jd pinduoduo finance", RulePackMode::Direct},

        // 3. System (4)
        {"ms_cdn", RulePackCategory::System, 30,
         "Windows 更新", "Windows Update",
         "系统补丁 / 商店 / VS / Office", "WinUpdate / Store / VS / Office CDN",
         "windows update msstore office visualstudio vscode cdn microsoft", RulePackMode::Direct},
        {"microsoft", RulePackCategory::System, 57,
         "微软服务", "Microsoft",
         "MSA 登录 / Bing / Xbox", "MSA / Bing / Xbox / Live",
         "microsoft bing xbox live outlook office365 login", RulePackMode::Direct},
        {"onedrive", RulePackCategory::System, 50,
         "OneDrive", "OneDrive",
         "OneDrive / SharePoint 同步", "OneDrive / SharePoint Sync",
         "onedrive sharepoint 1drv sync cloud microsoft", RulePackMode::Direct},
        {"apple", RulePackCategory::System, 58,
         "Apple 服务", "Apple",
         "iCloud / Music · 固件直连", "iCloud / Apple Music · Updates Direct",
         "apple icloud appstore ios macos music tvplus", RulePackMode::Direct},

        // 4. Game (4)
        {"game_dl", RulePackCategory::Game, 31,
         "游戏下载", "Game CDN",
         "SteamPipe / Epic / 主机下载", "SteamPipe / Epic / GOG / Console DL",
         "steamcontent steampipe epic gog xbox nintendo download cdn", RulePackMode::Direct},
        {"steam", RulePackCategory::Game, 56,
         "Steam 商店", "Steam Store",
         "商店 / 社区 / 工坊 / EA / 暴雪", "Store / Community / Workshop / EA",
         "steam steamcommunity workshop epic ea origin blizzard ubisoft gog", RulePackMode::Proxy},
        {"wegame", RulePackCategory::Game, 41,
         "WeGame", "WeGame",
         "WeGame / 英雄联盟 / 腾讯游戏", "WeGame / LoL / Tencent Games",
         "wegame lol leagueoflegends riot tencent games tgp rail", RulePackMode::Direct},
        {"game_booster", RulePackCategory::Game, 20,
         "网游加速器", "Game Boosters",
         "UU远程 / 加速器 / 雷神 / 奇游", "UU Remote / Boosters / Leigod / Qiyou",
         "uu uuremote uuyc gameviewer remote leigod qiyou xunyou steam++ watttoolkit booster accelerator", RulePackMode::Direct},

        // 5. Scholar (3)
        {"scholar_cn", RulePackCategory::Scholar, 32,
         "国内学术", "CN Scholar",
         "知网 / 万方 / CARSI / edu.cn", "CNKI / Wanfang / CARSI / edu.cn",
         "cnki wanfang chaoxing yuketang carsi edu cas campus scholar", RulePackMode::Direct},
        {"scholar_pub", RulePackCategory::Scholar, 33,
         "国际期刊", "Publishers",
         "IEEE / Nature / Elsevier / ACM", "IEEE / Nature / Science / Elsevier",
         "ieee elsevier sciencedirect springer nature science wiley acm jstor mdpi doi clarivate", RulePackMode::Direct},
        {"scholar_global", RulePackCategory::Scholar, 52,
         "海外学术", "Global Scholar",
         "arXiv / Overleaf / Zotero / HF", "Google Scholar / arXiv / Overleaf / HF",
         "google-scholar arxiv overleaf zotero huggingface kaggle scihub libgen annas openreview acl", RulePackMode::Proxy},

        // 6. Dev (3)
        {"github", RulePackCategory::Dev, 53,
         "GitHub", "GitHub",
         "GitHub / GitLab / ghcr / SSH", "GitHub / GitLab / ghcr.io / SSH IP",
         "git github gitlab ghcr ssh code", RulePackMode::Proxy},
        {"containers", RulePackCategory::Dev, 54,
         "容器镜像", "Containers",
         "Docker / Quay / GCR / K8s", "Docker / Quay / GCR / K8s Registry",
         "docker container quay gcr k8s registry image", RulePackMode::Proxy},
        {"dev_tools", RulePackCategory::Dev, 55,
         "开发包源", "Dev Registries",
         "PyPI / npm / Rust · 免国内镜", "PyPI / npm / Rust / JetBrains",
         "npm pypi python rust cargo golang homebrew jetbrains vercel stackoverflow mirror", RulePackMode::Proxy},

        // 7. Ai (2)
        {"ai_cli", RulePackCategory::Ai, 51,
         "国际大模型", "Global AI",
         "Claude / OpenAI / Gemini / Cursor", "Claude / OpenAI / Gemini / Cursor",
         "claude anthropic openai chatgpt gemini deepmind cursor windsurf perplexity groq copilot codex openrouter", RulePackMode::Proxy},
        {"ai_cn", RulePackCategory::Ai, 34,
         "国产大模型", "CN AI",
         "DeepSeek / 豆包 / Kimi / 硅基", "DeepSeek / Doubao / Moonshot / Zhipu",
         "deepseek doubao moonshot kimi siliconflow minimax zhipu qwen dashscope ai cn", RulePackMode::Direct},

        // 8. Comm (3)
        {"google", RulePackCategory::Comm, 61,
         "Google 服务", "Google",
         "Google / FCM / 8.8.8.8", "Google / FCM / DNS 8.8.8.8",
         "google gmail gdrive fcm android chrome", RulePackMode::Proxy},
        {"telegram", RulePackCategory::Comm, 59,
         "Telegram", "Telegram",
         "Telegram 客户端 / MTProto", "Telegram Client / MTProto IP",
         "telegram tg mtproto", RulePackMode::Proxy},
        {"discord_social", RulePackCategory::Comm, 60,
         "国际社交", "Global Social",
         "Discord / X / Reddit / WA", "Discord / X / Reddit / WhatsApp",
         "discord x twitter reddit facebook instagram whatsapp signal line social", RulePackMode::Proxy},

        // 9. Media (2)
        {"cn_media", RulePackCategory::Media, 44,
         "国内影音", "CN Media",
         "B站 / 抖音 / 网易云 / 爱奇艺", "Bilibili / Douyin / NetEase / iQIYI",
         "bilibili douyin xiaohongshu sina iqiyi youku netease cloudmusic mihoyo media", RulePackMode::Direct},
        {"streaming", RulePackCategory::Media, 62,
         "国际流媒体", "Global Streaming",
         "YouTube / Netflix / Spotify", "YouTube / Netflix / Spotify / Disney+",
         "youtube netflix spotify disney twitch tiktok bahamut primevideo hbo streaming", RulePackMode::Proxy},

        // 10. Download (2)
        {"cn_netdisk", RulePackCategory::Download, 45,
         "国内网盘", "CN Netdisk",
         "百度 / 阿里盘 / 夸克 / 迅雷", "Baidu / Aliyun / Quark / Xunlei",
         "baidunetdisk aliyundrive quark 115 xunlei thunder idm netdisk", RulePackMode::Direct},
        {"bt_pt", RulePackCategory::Download, 46,
         "PT 种子", "BT / PT",
         "qBittorrent / PT / Tracker", "qBittorrent / Transmission / Tracker",
         "qbittorrent transmission bitcomet utorrent motrix bt pt tracker torrent", RulePackMode::Direct},
    }};
    return kPacks;
}

const BuiltinRulePackMeta* find_builtin_rule_pack(std::string_view id) noexcept {
    const auto trimmed = trim_sv(id);
    for (const auto& meta : builtin_rule_packs()) {
        if (iequals(meta.id, trimmed)) return &meta;
    }
    return nullptr;
}

std::span<const BuiltinRuleEntry> builtin_pack_entries(std::string_view pack_id) noexcept {
    const auto id = trim_sv(pack_id);
    if (iequals(id, "lan_private")) return kEntriesLanPrivate;
    if (iequals(id, "mesh_vpn")) return kEntriesMeshVpn;
    if (iequals(id, "tencent")) return kEntriesTencent;
    if (iequals(id, "cn_collab")) return kEntriesCnCollab;
    if (iequals(id, "cn_finance")) return kEntriesCnFinance;
    if (iequals(id, "ms_cdn")) return kEntriesMsCdn;
    if (iequals(id, "microsoft")) return kEntriesMicrosoft;
    if (iequals(id, "onedrive")) return kEntriesOneDrive;
    if (iequals(id, "apple")) return kEntriesApple;
    if (iequals(id, "game_dl")) return kEntriesGameDl;
    if (iequals(id, "steam")) return kEntriesSteam;
    if (iequals(id, "wegame")) return kEntriesWeGame;
    if (iequals(id, "game_booster")) return kEntriesGameBooster;
    if (iequals(id, "scholar_cn")) return kEntriesScholarCn;
    if (iequals(id, "scholar_pub")) return kEntriesScholarPub;
    if (iequals(id, "scholar_global")) return kEntriesScholarGlobal;
    if (iequals(id, "github")) return kEntriesGithub;
    if (iequals(id, "containers")) return kEntriesContainers;
    if (iequals(id, "dev_tools")) return kEntriesDevTools;
    if (iequals(id, "ai_cli")) return kEntriesAiCli;
    if (iequals(id, "ai_cn")) return kEntriesAiCn;
    if (iequals(id, "google")) return kEntriesGoogle;
    if (iequals(id, "telegram")) return kEntriesTelegram;
    if (iequals(id, "discord_social")) return kEntriesDiscordSocial;
    if (iequals(id, "cn_media")) return kEntriesCnMedia;
    if (iequals(id, "streaming")) return kEntriesStreaming;
    if (iequals(id, "cn_netdisk")) return kEntriesCnNetdisk;
    if (iequals(id, "bt_pt")) return kEntriesBtPt;
    return {};
}

std::span<const std::string_view> builtin_pack_android_packages(std::string_view pack_id) noexcept {
    const auto id = trim_sv(pack_id);
    if (iequals(id, "mesh_vpn")) return kAndroidPkgsMeshVpn;
    if (iequals(id, "tencent")) return kAndroidPkgsTencent;
    if (iequals(id, "cn_collab")) return kAndroidPkgsCnCollab;
    if (iequals(id, "cn_finance")) return kAndroidPkgsCnFinance;
    if (iequals(id, "onedrive")) return kAndroidPkgsOneDrive;
    if (iequals(id, "apple")) return kAndroidPkgsApple;
    if (iequals(id, "wegame")) return kAndroidPkgsWeGame;
    if (iequals(id, "game_booster")) return kAndroidPkgsGameBooster;
    if (iequals(id, "github")) return kAndroidPkgsGithub;
    if (iequals(id, "ai_cli")) return kAndroidPkgsAiCli;
    if (iequals(id, "telegram")) return kAndroidPkgsTelegram;
    if (iequals(id, "discord_social")) return kAndroidPkgsDiscordSocial;
    if (iequals(id, "cn_media")) return kAndroidPkgsCnMedia;
    if (iequals(id, "streaming")) return kAndroidPkgsStreaming;
    if (iequals(id, "cn_netdisk")) return kAndroidPkgsCnNetdisk;
    if (iequals(id, "bt_pt")) return kAndroidPkgsBtPt;
    return {};
}

std::vector<std::string> emit_builtin_pack_clash_lines(
    std::string_view pack_id,
    RulePackMode mode,
    std::string_view target_policy,
    TargetPlatform platform) {
    std::vector<std::string> out;
    if (mode == RulePackMode::Off || trim_sv(target_policy).empty()) return out;
    const auto entries = builtin_pack_entries(pack_id);
    const std::string_view pol = trim_sv(target_policy);

    if (platform == TargetPlatform::Android) {
        const auto pkgs = builtin_pack_android_packages(pack_id);
        out.reserve(pkgs.size() + entries.size());
        for (const std::string_view pkg : pkgs) {
            out.push_back(std::format("PROCESS-NAME,{},{}", pkg, pol));
        }
        for (const auto& e : entries) {
            if (e.rule_type == "PROCESS-NAME" || iends_with(e.payload, ".exe")) {
                continue;
            }
            const std::string_view effective_pol =
                (e.force_direct_in_proxy_mode && mode == RulePackMode::Proxy) ? std::string_view("DIRECT") : pol;
            if (e.no_resolve) {
                out.push_back(std::format("{},{},{},no-resolve", e.rule_type, e.payload, effective_pol));
            } else {
                out.push_back(std::format("{},{},{}", e.rule_type, e.payload, effective_pol));
            }
        }
        return out;
    }

    out.reserve(entries.size());
    for (const auto& e : entries) {
        const std::string_view effective_pol =
            (e.force_direct_in_proxy_mode && mode == RulePackMode::Proxy) ? std::string_view("DIRECT") : pol;
        if (e.no_resolve) {
            out.push_back(std::format("{},{},{},no-resolve", e.rule_type, e.payload, effective_pol));
        } else {
            out.push_back(std::format("{},{},{}", e.rule_type, e.payload, effective_pol));
        }
    }
    return out;
}

std::pair<std::string, std::string> format_builtin_pack_detail_lines(
    std::string_view pack_id,
    RulePackMode mode,
    bool localize_zh) {
    const auto entries = builtin_pack_entries(pack_id);
    if (entries.empty()) return {{}, {}};

    std::vector<std::string> procs;
    std::vector<std::string> domains_or_tags;
    std::vector<std::string> cidrs;
    std::vector<std::string> direct_exemptions;

    for (const auto& e : entries) {
        if (e.force_direct_in_proxy_mode && mode == RulePackMode::Proxy) {
            direct_exemptions.emplace_back(e.payload);
            continue;
        }
        if (e.rule_type == "PROCESS-NAME") {
            procs.emplace_back(e.payload);
        } else if (e.rule_type == "IP-CIDR" || e.rule_type == "IP-CIDR6") {
            cidrs.emplace_back(e.payload);
        } else {
            domains_or_tags.push_back(display_rule_payload(e.rule_type, e.payload, localize_zh));
        }
    }

    auto join_preview = [](const std::vector<std::string>& items, size_t max_show) -> std::string {
        std::string s;
        const size_t n = std::min(items.size(), max_show);
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) s.append(", ");
            s.append(items[i]);
        }
        if (items.size() > max_show) {
            s.append(std::format(" +{}", items.size() - max_show));
        }
        return s;
    };

    std::string line1;
    std::string line2;

    if (!procs.empty()) {
        line1 = std::format("{}: {}",
                            localize_zh ? "进程" : "Process",
                            join_preview(procs, 3));
    } else if (!domains_or_tags.empty()) {
        line1 = std::format("{}: {}",
                            localize_zh ? "站点" : "Match",
                            join_preview(domains_or_tags, 3));
    } else if (!cidrs.empty()) {
        line1 = std::format("{}: {}",
                            localize_zh ? "网段" : "CIDR",
                            join_preview(cidrs, 2));
    }

    if (!direct_exemptions.empty()) {
        line2 = std::format("{}: {}",
                            localize_zh ? "豁免直连" : "Direct Exempt",
                            join_preview(direct_exemptions, 3));
    } else if (!procs.empty() && !domains_or_tags.empty()) {
        line2 = std::format("{}: {}",
                            localize_zh ? "站点" : "Match",
                            join_preview(domains_or_tags, 3));
    } else if (!cidrs.empty() && (!procs.empty() || !domains_or_tags.empty())) {
        line2 = std::format("{}: {}",
                            localize_zh ? "网段" : "CIDR",
                            join_preview(cidrs, 2));
    } else {
        line2 = localize_zh
                    ? std::format("共 {} 条原子规则", entries.size())
                    : std::format("{} atomic rules", entries.size());
    }

    return {std::move(line1), std::move(line2)};
}

std::vector<RulePackConfig> default_rule_pack_configs() {
    std::vector<RulePackConfig> out;
    const auto packs = builtin_rule_packs();
    out.reserve(packs.size());
    for (const auto& meta : packs) {
        out.push_back(RulePackConfig{std::string(meta.id), meta.default_mode, {}});
    }
    return out;
}

std::vector<RulePackConfig> normalize_rule_pack_configs(const std::vector<RulePackConfig>& raw) {
    std::vector<RulePackConfig> out;
    const auto packs = builtin_rule_packs();
    out.reserve(packs.size());

    auto find_raw = [&](std::string_view id) -> const RulePackConfig* {
        for (const auto& item : raw) {
            if (iequals(trim_sv(item.id), id)) return &item;
        }
        return nullptr;
    };

    for (const auto& meta : packs) {
        RulePackConfig cfg{std::string(meta.id), meta.default_mode, {}};
        if (const auto* exact = find_raw(meta.id)) {
            cfg.mode = exact->mode;
            cfg.policy_override = trim_copy(exact->policy_override);
        } else if (const auto legacy_id = legacy_parent_id_for(meta.id); !legacy_id.empty()) {
            if (const auto* leg = find_raw(legacy_id)) {
                cfg.mode = leg->mode;
                cfg.policy_override = trim_copy(leg->policy_override);
            }
        }
        out.push_back(std::move(cfg));
    }
    return out;
}

std::expected<TunScopeEntry, std::string> parse_tun_scope_entry(
    std::string_view raw,
    std::string_view note) {
    std::string_view sv = trim_sv(raw);
    while (sv.size() >= 2 &&
           ((sv.front() == '"' && sv.back() == '"') || (sv.front() == '\'' && sv.back() == '\''))) {
        sv = trim_sv(sv.substr(1, sv.size() - 2));
    }
    if (sv.empty()) {
        return std::unexpected("TUN scope entry must not be empty");
    }
    std::string clean_note = trim_copy(note);

    auto looks_like_v4_chars = [](std::string_view s) noexcept {
        bool has_dot = false;
        for (char c : s) {
            if (c == '.') has_dot = true;
            else if (c < '0' || c > '9') return false;
        }
        return has_dot && !s.empty();
    };
    auto is_drive_path = [](std::string_view s) noexcept {
        return s.size() >= 2 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':';
    };

    const bool has_backslash = (sv.find('\\') != std::string_view::npos);
    const auto slash = sv.rfind('/');

    // 1. CIDR form: <ip>/<prefix>
    if (slash != std::string_view::npos && !has_backslash && !is_drive_path(sv)) {
        const std::string_view addr = sv.substr(0, slash);
        const std::string_view plen_sv = sv.substr(slash + 1);
        std::array<uint8_t, 4> v4{};
        std::array<uint8_t, 16> v6{};
        if (parse_ipv4(addr, v4)) {
            uint32_t plen = 0;
            const auto [p, ec] = std::from_chars(plen_sv.data(), plen_sv.data() + plen_sv.size(), plen);
            if (ec != std::errc() || p != plen_sv.data() + plen_sv.size() || plen_sv.empty() || plen > 32) {
                return std::unexpected("Invalid IPv4 CIDR prefix length (expected 0-32)");
            }
            return TunScopeEntry{TunScopeEntryKind::Cidr, std::format("{}/{}", addr, plen), std::move(clean_note)};
        }
        if (parse_ipv6(addr, v6)) {
            uint32_t plen = 0;
            const auto [p, ec] = std::from_chars(plen_sv.data(), plen_sv.data() + plen_sv.size(), plen);
            if (ec != std::errc() || p != plen_sv.data() + plen_sv.size() || plen_sv.empty() || plen > 128) {
                return std::unexpected("Invalid IPv6 CIDR prefix length (expected 0-128)");
            }
            return TunScopeEntry{TunScopeEntryKind::Cidr, std::format("{}/{}", addr, plen), std::move(clean_note)};
        }
        if (looks_like_v4_chars(addr)) {
            return std::unexpected(std::format("Invalid IPv4 CIDR address: {}", sv));
        }
        if (addr.find(':') != std::string_view::npos) {
            return std::unexpected(std::format("Invalid IPv6 CIDR address: {}", sv));
        }
    }

    // 2. Bare IPv4 / IPv6 address (auto-append /32 or /128)
    if (!has_backslash && slash == std::string_view::npos) {
        std::array<uint8_t, 4> v4{};
        if (parse_ipv4(sv, v4)) {
            return TunScopeEntry{TunScopeEntryKind::Cidr, std::format("{}/32", sv), std::move(clean_note)};
        }
        std::array<uint8_t, 16> v6{};
        if (parse_ipv6(sv, v6)) {
            return TunScopeEntry{TunScopeEntryKind::Cidr, std::format("{}/128", sv), std::move(clean_note)};
        }
        if (looks_like_v4_chars(sv)) {
            return std::unexpected(std::format("Invalid IPv4 address: {}", sv));
        }
        if (sv.find(':') != std::string_view::npos) {
            return std::unexpected(std::format("Invalid IPv6 address or illegal ':' in process name: {}", sv));
        }
    }

    // 3. Executable process name (strip any directory prefix)
    std::string_view proc_sv = sv;
    if (const auto sep = proc_sv.find_last_of("\\/"); sep != std::string_view::npos) {
        proc_sv = trim_sv(proc_sv.substr(sep + 1));
    }
    if (proc_sv.empty()) {
        return std::unexpected("Process name cannot be empty");
    }
    if (proc_sv.front() == '.' || proc_sv.back() == '.') {
        return std::unexpected(std::format("Invalid process name: {}", proc_sv));
    }
    for (unsigned char ch : proc_sv) {
        if (ch < 0x20 || ch == 0x7F || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '|' || ch == '?' || ch == '*' || ch == ',' || ch == '(' || ch == ')' ||
            ch == '\\' || ch == '/') {
            return std::unexpected(std::format("Process name contains illegal characters: {}", proc_sv));
        }
    }
    std::string proc(proc_sv);
    if (proc.find('.') == std::string::npos) {
        proc.append(".exe");
    }
    return TunScopeEntry{TunScopeEntryKind::Process, std::move(proc), std::move(clean_note)};
}

} // namespace cclash::domain
