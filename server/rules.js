/** Categorization rules based on path patterns and activity age. */

const DAY = 24 * 60 * 60 * 1000;

const SAFE_PATTERNS = [
  /\\Windows\.old$/i,
  /\\WUDownloadCache$/i,
  /\\Package Cache$/i,
  /\\Temp$/i,
  /\\AppData\\Local\\Temp$/i,
  /\\qycache$/i,
  /\\OnethingtLiteData$/i,
  /\\360驱动大师目录$/i,
  /\\Program Files(?: \(x86\))?\\360$/i,
  /\\Program Files(?: \(x86\))?\\tlxsoft$/i,
  /\\Program Files(?: \(x86\))?\\TianCity$/i,
  /\\Program Files(?: \(x86\))?\\Warcraft III$/i,
  /dzclient$/i,
  /PopKart_Setup/i,
  /uqidashiuefi\.exe$/i,
];

const MEDIA_PATTERNS = [
  /\\KanKan$/i,
  /\\CloudMusic$/i,
  /\\backup$/i,
  /\\实用软件$/i,
  /\\英语教学$/i,
  /\\西部文件$/i,
  /\\西部$/i,
  /\\桌面$/i,
  /\\驱动$/i,
  /\\qqchat$/i,
  /BluRay|Blu-ray|1080p|WEB-DL|x264|x265|TrueHD/i,
  /\.(mkv|mp4|avi|iso)$/i,
];

const PERSONAL_PATTERNS = [
  /相册/i,
  /照片/i,
  /宝宝照/i,
  /婚礼/i,
  /\\Photo$/i,
  /DCIM/i,
  /摄影/i,
  /iPhone/i,
];

const KEEP_PATTERNS = [
  /\\Users\\[^\\]+$/i,
  /\\Steam$/i,
  /\\SteamLibrary$/i,
  /\\Program Files(?: \(x86\))?\\Steam$/i,
  /\\WeChat Files$/i,
  /\\WXWork$/i,
  /\\xwechat_files$/i,
  /\\Switch$/i,
  /\\Tencent$/i,
  /\\SogouInput$/i,
  /\\war3$/i,
  /\\doubao$/i,
  /\\Program Files\\Tencent$/i,
  /pagefile\.sys$/i,
  /hiberfil\.sys$/i,
  /\\System Volume Information$/i,
  /\\\$Recycle\.Bin$/i,
  /\\Windows$/i,
  /\\Users\\[^\\]+\\AppData$/i,
];

function daysSince(date) {
  if (!date) return null;
  const t = new Date(date).getTime();
  if (Number.isNaN(t)) return null;
  return Math.floor((Date.now() - t) / DAY);
}

function matchAny(path, patterns) {
  return patterns.some((re) => re.test(path));
}

/**
 * @param {{ path: string, sizeGB: number, lastActivity: string|null }} item
 * @returns {{ category: 'safe'|'media'|'personal'|'keep'|'review', reason: string, risk: 'low'|'medium'|'high' }}
 */
function classify(item) {
  const p = item.path;
  const age = daysSince(item.lastActivity);

  if (matchAny(p, KEEP_PATTERNS)) {
    return {
      category: 'keep',
      reason: '仍在使用或系统关键，默认保留',
      risk: 'high',
    };
  }

  if (matchAny(p, PERSONAL_PATTERNS)) {
    return {
      category: 'personal',
      reason: '个人相册/纪念内容，请确认后再删',
      risk: 'high',
    };
  }

  if (matchAny(p, SAFE_PATTERNS)) {
    return {
      category: 'safe',
      reason: '旧软件、缓存或系统残留',
      risk: 'low',
    };
  }

  if (matchAny(p, MEDIA_PATTERNS)) {
    return {
      category: 'media',
      reason: '旧影音或安装包备份',
      risk: 'medium',
    };
  }

  // Heuristic: large + stale
  if (item.sizeGB >= 1 && age !== null && age >= 365 * 2) {
    if (item.sizeGB >= 5) {
      return {
        category: 'media',
        reason: `超过 2 年未写入（约 ${Math.round(age / 30)} 个月）`,
        risk: 'medium',
      };
    }
    return {
      category: 'safe',
      reason: `超过 2 年未写入（约 ${Math.round(age / 30)} 个月）`,
      risk: 'low',
    };
  }

  if (item.sizeGB >= 2 && age !== null && age >= 365) {
    return {
      category: 'review',
      reason: `约 1 年以上未写入（${Math.round(age / 30)} 个月）`,
      risk: 'medium',
    };
  }

  if (age !== null && age < 90) {
    return {
      category: 'keep',
      reason: '近 3 个月仍有写入',
      risk: 'high',
    };
  }

  return {
    category: 'review',
    reason: '体积较大，建议人工确认',
    risk: 'medium',
  };
}

module.exports = { classify, daysSince };
