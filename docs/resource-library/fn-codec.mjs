import {crc32} from './codec.mjs';
import fnCatalog from './src/lib/fn-catalog.json' with {type: 'json'};
export {fnCatalog};

export const FN3_MAGIC = 0x50334E46; // "FN3P"
export const FN3_VER = 3;
export const FN3_SIZE = 320;
export const FN3_V2_VER = 2;
export const FN3_V2_SIZE = 224;
export const FN3_FLAG_PAGE1_OVERRIDE = 1;
export const FN3_EMPTY_SLOT = 0x575;
export const FN3_PAGES = 3;
export const FN3_SLOTS = 12;

const STILL_CUSTOM_SLOTS = new Set([0x430, 0x635, 0x636, 0x637, 0x638, 0x639, 0x63a, 0x63b, 0x63c, 0x63d, 0x63e, 0x63f, 0x640, 0x641, 0x642, 0x643, 0x644]);
const MOVIE_CUSTOM_SLOTS = new Set([0x430, 0x635, 0x638, 0x63b, 0x63c, 0x63d, 0x63e, 0x63f, 0x640, 0x641, 0x642, 0x643, 0x644, 0x645, 0x647]);
const STILL_ALLOWED = new Set([...fnCatalog.stillAllowed, ...STILL_CUSTOM_SLOTS]);
const MOVIE_ALLOWED = new Set([...fnCatalog.movieAllowed, ...MOVIE_CUSTOM_SLOTS]);

export function isSlotAllowed(slot, isMovie) {
  return (isMovie ? MOVIE_ALLOWED : STILL_ALLOWED).has(slot >>> 0);
}

export function defaultFnConfig() {
  return {
    page: 0,
    page1Override: true,
    still: [
      [0x4fb, 0x1f0, 0x200, 0x20c, 0x20d, 0x1b4, 0x1cc, 0x1d0, 0x1d1, 0x1e0, 0x1e5, 0x1e6],
      [0x635, 0x63b, 0x63e, 0x63c, 0x63f, 0x640, 0x643, 0x644, 0x63d, 0x430, 0x641, 0x638],
      [0x021, 0x0ae, 0x146, 0x155, 0x13b, 0x132, 0x188, 0x1ee, 0x220, 0x1b7, 0x1e1, 0x18c],
    ],
    movie: [
      [0x1f0, 0x200, 0x20c, 0x20d, 0x1fc, 0x1fd, 0x1b4, 0x1cc, 0x1e0, 0x1e6, 0x16d, 0x159],
      [0x635, 0x645, 0x146, 0x429, 0x1e9, 0x1e8, 0x430, 0x63d, 0x641, 0x63c, 0x638, 0x647],
      [0x022, 0x0ae, 0x0ba, 0x156, 0x159, 0x15b, 0x16e, 0x188, 0x197, 0x1ee, 0x218, 0x427],
    ],
  };
}

export const FN_PRESETS = {
  default: {
    id: 'default',
    label: '默认 3 页魔改',
    description: '第 1 页索尼经典常用，第 2 页照片/视频专属魔改（含 3D-LUT/连拍/RAW色深/波形图），第 3 页高频进阶工具',
    build: () => defaultFnConfig(),
  },
  street: {
    id: 'street',
    label: '人文扫街优先',
    description: '照片第 1 页置顶自定义滤镜、Ultra HDR、旁轴亮线、电子连拍加速、RAW色深与静音快门',
    build: () => {
      const cfg = defaultFnConfig();
      cfg.still[0] = [0x635, 0x63b, 0x63c, 0x644, 0x643, 0x146, 0x1f0, 0x200, 0x20c, 0x1b4, 0x1e0, 0x1c3];
      cfg.still[1] = [0x63e, 0x63f, 0x640, 0x63d, 0x430, 0x641, 0x638, 0x636, 0x639, 0x021, 0x0ae, 0x1ee];
      return cfg;
    },
  },
  cinema: {
    id: 'cinema',
    label: '电影机监看优先',
    description: '视频第 1 页置顶显示/选择 3D-LUT、波形图、像素测光、屏幕校色、自定义滤镜与图片配置文件',
    build: () => {
      const cfg = defaultFnConfig();
      cfg.movie[0] = [0x429, 0x1e9, 0x430, 0x63d, 0x641, 0x1e8, 0x635, 0x0ba, 0x156, 0x1ee, 0x159, 0x16d];
      return cfg;
    },
  },
};

export function encodeFnConfig(cfg) {
  if (!cfg || !Array.isArray(cfg.still) || !Array.isArray(cfg.movie) ||
      cfg.still.length !== FN3_PAGES || cfg.movie.length !== FN3_PAGES) {
    throw new Error('Fn 配置必须包含照片与视频各 3 页');
  }
  const page = Number.isInteger(cfg.page) && cfg.page >= 0 && cfg.page < FN3_PAGES ? cfg.page : 0;
  const flags = cfg.page1Override ? FN3_FLAG_PAGE1_OVERRIDE : 0;
  const out = new Uint8Array(FN3_SIZE);
  const view = new DataView(out.buffer);

  view.setUint32(0, FN3_MAGIC, true);
  view.setUint32(4, FN3_VER, true);
  view.setUint32(8, FN3_SIZE, true);
  view.setUint32(16, page, true);
  view.setUint32(20, flags, true);

  let off = 32;
  for (let p = 0; p < FN3_PAGES; p++) {
    if (!Array.isArray(cfg.still[p]) || cfg.still[p].length !== FN3_SLOTS) {
      throw new Error(`照片第 ${p + 1} 页必须包含 12 个槽位`);
    }
    for (let i = 0; i < FN3_SLOTS; i++) {
      const v = cfg.still[p][i] >>> 0;
      if (!isSlotAllowed(v, false)) {
        throw new Error(`照片第 ${p + 1} 页槽位 ${i + 1} 包含不支持的 ID: 0x${v.toString(16)}`);
      }
      view.setUint32(off, v, true);
      off += 4;
    }
  }
  for (let p = 0; p < FN3_PAGES; p++) {
    if (!Array.isArray(cfg.movie[p]) || cfg.movie[p].length !== FN3_SLOTS) {
      throw new Error(`视频第 ${p + 1} 页必须包含 12 个槽位`);
    }
    for (let i = 0; i < FN3_SLOTS; i++) {
      const v = cfg.movie[p][i] >>> 0;
      if (!isSlotAllowed(v, true)) {
        throw new Error(`视频第 ${p + 1} 页槽位 ${i + 1} 包含不支持的 ID: 0x${v.toString(16)}`);
      }
      view.setUint32(off, v, true);
      off += 4;
    }
  }
  view.setUint32(12, crc32(out.subarray(16)), true);
  return out;
}

export function decodeFnConfig(input) {
  const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
  if (bytes.length === 0) {
    const def = defaultFnConfig();
    def.page1Override = false;
    return def;
  }
  if (bytes.length < 32) throw new Error('FN3CFG.BIN 文件长度过短');
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (view.getUint32(0, true) !== FN3_MAGIC) throw new Error('不是有效的 FN3CFG.BIN（缺少 FN3P 文件头）');
  const ver = view.getUint32(4, true);
  const sz = view.getUint32(8, true);
  const storedCrc = view.getUint32(12, true);
  const cfg = defaultFnConfig();

  if (ver === FN3_VER) {
    if (bytes.length !== FN3_SIZE || sz !== FN3_SIZE) throw new Error('FN3CFG.BIN v3 文件大小应为 320 字节');
    if (storedCrc !== crc32(bytes.subarray(16))) throw new Error('FN3CFG.BIN CRC32 校验失败');
    const page = view.getUint32(16, true);
    const flags = view.getUint32(20, true);
    if (page >= FN3_PAGES || (flags & ~FN3_FLAG_PAGE1_OVERRIDE) !== 0) throw new Error('FN3CFG.BIN 标志位非法');
    cfg.page = page;
    cfg.page1Override = (flags & FN3_FLAG_PAGE1_OVERRIDE) !== 0;
    let off = 32;
    for (let p = 0; p < FN3_PAGES; p++) {
      for (let i = 0; i < FN3_SLOTS; i++) {
        const v = view.getUint32(off, true);
        if (!isSlotAllowed(v, false)) throw new Error(`照片第 ${p + 1} 页含非法槽位 0x${v.toString(16)}`);
        cfg.still[p][i] = v;
        off += 4;
      }
    }
    for (let p = 0; p < FN3_PAGES; p++) {
      for (let i = 0; i < FN3_SLOTS; i++) {
        const v = view.getUint32(off, true);
        if (!isSlotAllowed(v, true)) throw new Error(`视频第 ${p + 1} 页含非法槽位 0x${v.toString(16)}`);
        cfg.movie[p][i] = v;
        off += 4;
      }
    }
    return cfg;
  }

  if (ver === FN3_V2_VER) {
    if (bytes.length !== FN3_V2_SIZE || sz !== FN3_V2_SIZE) throw new Error('FN3CFG.BIN v2 文件大小应为 224 字节');
    if (storedCrc !== crc32(bytes.subarray(16))) throw new Error('FN3CFG.BIN v2 CRC32 校验失败');
    const page = view.getUint32(16, true);
    if (page >= FN3_PAGES) throw new Error('FN3CFG.BIN v2 页码非法');
    cfg.page = page;
    cfg.page1Override = false;
    let off = 32;
    for (let p = 1; p < FN3_PAGES; p++) {
      for (let i = 0; i < FN3_SLOTS; i++) {
        const v = view.getUint32(off, true);
        if (!isSlotAllowed(v, false)) throw new Error(`照片第 ${p + 1} 页含非法槽位 0x${v.toString(16)}`);
        cfg.still[p][i] = v;
        off += 4;
      }
    }
    for (let p = 1; p < FN3_PAGES; p++) {
      for (let i = 0; i < FN3_SLOTS; i++) {
        const v = view.getUint32(off, true);
        if (!isSlotAllowed(v, true)) throw new Error(`视频第 ${p + 1} 页含非法槽位 0x${v.toString(16)}`);
        cfg.movie[p][i] = v;
        off += 4;
      }
    }
    return cfg;
  }

  throw new Error(`不支持的 FN3CFG.BIN 版本：v${ver}`);
}

export function encodeResetFnConfig() {
  return new Uint8Array(0);
}
