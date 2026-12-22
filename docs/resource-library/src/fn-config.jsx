import {useState, useEffect, useRef, useMemo} from 'react';
import {DndContext, PointerSensor, KeyboardSensor, closestCenter, useSensor, useSensors} from '@dnd-kit/core';
import {SortableContext, useSortable, rectSortingStrategy, sortableKeyboardCoordinates, arrayMove} from '@dnd-kit/sortable';
import {CSS} from '@dnd-kit/utilities';
import {
  Camera, Video, Download, Upload, RotateCcw, Search, Sparkles,
  Grid3x3, Copy, Trash2, Check, Layers, SlidersHorizontal, ArrowLeftRight
} from 'lucide-react';
import {toast} from 'sonner';
import {Button} from '@/components/ui/button';
import {download} from '@/lib/resources';
import {
  fnCatalog,
  FN3_EMPTY_SLOT,
  FN_PRESETS,
  defaultFnConfig,
  encodeFnConfig,
  decodeFnConfig,
  encodeResetFnConfig,
  isSlotAllowed,
} from '../fn-codec.mjs';

const STORAGE_KEY = 'r5-fn3-config-v3';
const GROUP_ORDER = [
  '魔改独家功能',
  '影像质量/记录',
  '曝光与测光',
  '对焦与识别',
  '色彩与白平衡',
  '监看与辅助',
  '拍摄与快门',
  '防抖与变焦',
  '音频与闪光',
  '文件与自定义',
];

function loadSavedConfig() {
  try {
    const raw = JSON.parse(localStorage.getItem(STORAGE_KEY));
    if (raw && Array.isArray(raw.still) && Array.isArray(raw.movie) &&
        raw.still.length === 3 && raw.movie.length === 3) {
      // Validate via encoder so corrupt localStorage never breaks UI
      encodeFnConfig(raw);
      return raw;
    }
  } catch {}
  return defaultFnConfig();
}

function FnTile({id, slotIndex, slotVal, item, active, onSelect, onClear}) {
  const {attributes, listeners, setNodeRef, transform, transition, isDragging} = useSortable({id});
  const style = {transform: CSS.Transform.toString(transform), transition};
  const iconSrc = item?.iconKey ? fnCatalog.customIcons[item.iconKey] : null;
  const isEmpty = slotVal === FN3_EMPTY_SLOT;

  return (
    <div
      ref={setNodeRef}
      style={style}
      className={`fn-tile ${active ? 'is-active' : ''} ${isDragging ? 'is-dragging' : ''} ${isEmpty ? 'is-empty' : ''} ${item?.custom ? 'is-custom' : ''}`}
      onClick={onSelect}
      role="button"
      tabIndex={0}
      onKeyDown={e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); onSelect(); } }}
      aria-pressed={active}
      aria-label={`槽位 ${slotIndex + 1}：${item ? item.zh : `0x${slotVal.toString(16)}`}`}
      {...attributes}
      {...listeners}
    >
      <span className="fn-tile-idx">{slotIndex + 1}</span>
      {!isEmpty && (
        <button
          type="button"
          className="fn-tile-clear"
          title="设为未设定 (空槽)"
          aria-label={`清空槽位 ${slotIndex + 1}`}
          onPointerDown={e => e.stopPropagation()}
          onClick={e => { e.stopPropagation(); onClear(); }}
        >
          <Trash2 size={11}/>
        </button>
      )}
      <div className="fn-tile-art">
        {iconSrc ? (
          <img src={iconSrc} alt={item.zh} className="fn-tile-pixel-icon" draggable={false}/>
        ) : (
          <span className="fn-tile-code">{item ? item.short : `0x${slotVal.toString(16)}`}</span>
        )}
      </div>
      <span className="fn-tile-name">{item ? item.zh : `0x${slotVal.toString(16)}`}</span>
    </div>
  );
}

export function FnConfigurator() {
  const [cfg, setCfg] = useState(loadSavedConfig);
  const [mode, setMode] = useState('still'); // 'still' | 'movie'
  const [page, setPage] = useState(1); // default open Page 2 so user sees the 12 custom icons immediately!
  const [selectedSlot, setSelectedSlot] = useState(0);
  const [group, setGroup] = useState('魔改独家功能');
  const [query, setQuery] = useState('');
  const fileInputRef = useRef(null);

  useEffect(() => {
    try { localStorage.setItem(STORAGE_KEY, JSON.stringify(cfg)); } catch {}
  }, [cfg]);

  const sensors = useSensors(
    useSensor(PointerSensor, {activationConstraint: {distance: 6}}),
    useSensor(KeyboardSensor, {coordinateGetter: sortableKeyboardCoordinates}),
  );

  const itemBySlot = useMemo(() => {
    const m = new Map();
    for (const it of fnCatalog.items) m.set(it.slot, it);
    return m;
  }, []);

  const isMovie = mode === 'movie';
  const currentPages = cfg[mode];
  const currentSlots = currentPages[page];
  const activeSlotVal = currentSlots[selectedSlot];
  const activeItem = itemBySlot.get(activeSlotVal);

  // Map slotVal -> pages where it is already placed (e.g. "P1", "P2")
  const placedMap = useMemo(() => {
    const map = new Map();
    currentPages.forEach((pg, pi) => {
      pg.forEach((sv, si) => {
        if (sv === FN3_EMPTY_SLOT) return;
        if (!map.has(sv)) map.set(sv, []);
        map.get(sv).push(`第${pi + 1}页#${si + 1}`);
      });
    });
    return map;
  }, [currentPages]);

  const modeItems = useMemo(() => (
    fnCatalog.items.filter(it => (isMovie ? it.movie : it.still))
  ), [isMovie]);

  const groupedItems = useMemo(() => {
    const map = new Map();
    for (const g of GROUP_ORDER) map.set(g, []);
    for (const it of modeItems) {
      if (!map.has(it.group)) map.set(it.group, []);
      map.get(it.group).push(it);
    }
    return [...map.entries()].filter(([, arr]) => arr.length > 0);
  }, [modeItems]);

  const filteredItems = useMemo(() => {
    const q = query.trim().toLowerCase();
    return modeItems.filter(it => {
      if (group && !q && it.group !== group) return false;
      if (!q) return true;
      const hex = `0x${it.slot.toString(16)}`;
      return it.zh.toLowerCase().includes(q) ||
             it.en.toLowerCase().includes(q) ||
             it.short.toLowerCase().includes(q) ||
             it.group.toLowerCase().includes(q) ||
             hex.includes(q);
    });
  }, [modeItems, group, query]);

  const assignSlot = (slotVal) => {
    if (!isSlotAllowed(slotVal, isMovie)) {
      toast.error(`该选项不支持${isMovie ? '视频' : '静态照片'} Fn 菜单`);
      return;
    }
    setCfg(prev => {
      const next = structuredClone(prev);
      next[mode][page][selectedSlot] = slotVal;
      return next;
    });
    const it = itemBySlot.get(slotVal);
    toast.success(`第 ${page + 1} 页 · 槽位 ${selectedSlot + 1} → ${it ? it.zh : `0x${slotVal.toString(16)}`}`);
    setSelectedSlot(s => (s + 1) % 12);
  };

  const clearSlot = (idx) => {
    setCfg(prev => {
      const next = structuredClone(prev);
      next[mode][page][idx] = FN3_EMPTY_SLOT;
      return next;
    });
  };

  const handleDragEnd = ({active, over}) => {
    if (!over || active.id === over.id) return;
    const from = Number(String(active.id).split('-')[1]);
    const to = Number(String(over.id).split('-')[1]);
    if (Number.isNaN(from) || Number.isNaN(to) || from === to) return;
    setCfg(prev => {
      const next = structuredClone(prev);
      next[mode][page] = arrayMove(next[mode][page], from, to);
      return next;
    });
    setSelectedSlot(to);
  };

  const applyPreset = (presetId) => {
    const p = FN_PRESETS[presetId];
    if (!p) return;
    setCfg(p.build());
    toast.success(`已套用预设：${p.label}`);
  };

  const copyPageAcrossMode = () => {
    const other = isMovie ? 'still' : 'movie';
    const otherIsMovie = !isMovie;
    let copied = 0, skipped = 0;
    setCfg(prev => {
      const next = structuredClone(prev);
      for (let i = 0; i < 12; i++) {
        const sv = prev[mode][page][i];
        if (isSlotAllowed(sv, otherIsMovie)) {
          next[other][page][i] = sv;
          copied++;
        } else {
          skipped++;
        }
      }
      return next;
    });
    toast.success(`已同步第 ${page + 1} 页到${otherIsMovie ? '视频' : '照片'}（同步 ${copied} 项${skipped ? `，保留 ${skipped} 项模式专属槽` : ''}）`);
  };

  const exportBin = () => {
    try {
      const bin = encodeFnConfig(cfg);
      download(bin, 'FN3CFG.BIN');
      toast.success(`已生成 FN3CFG.BIN（${bin.length} 字节 · ${cfg.page1Override ? '含第 1–3 页全部生效' : '保留原厂第 1 页，第 2–3 页生效'}）`);
    } catch (e) {
      toast.error(e.message);
    }
  };

  const exportReset = () => {
    download(encodeResetFnConfig(), 'FN3CFG.BIN');
    toast.info('已下载 0 字节重置档 FN3CFG.BIN，放入 SD 根目录冷启动即可恢复默认');
  };

  const importBin = async (file) => {
    if (!file) return;
    try {
      const buf = await file.arrayBuffer();
      const parsed = decodeFnConfig(new Uint8Array(buf));
      setCfg(parsed);
      toast.success(`已导入 ${file.name}（${buf.byteLength === 0 ? '重置配置' : `${buf.byteLength} 字节`}）`);
    } catch (e) {
      toast.error(e.message);
    }
  };

  const tileIds = Array.from({length: 12}, (_, i) => `slot-${i}`);

  return (
    <div className="fn-workspace">
      <section className="catalog-panel fn-stage" aria-label="3 页 Fn 菜单实机模拟画布">
        <div className="fn-toolbar">
          <div className="fn-mode-switch" role="tablist" aria-label="拍摄模式">
            <button
              type="button"
              className={`fn-seg-btn ${!isMovie ? 'active' : ''}`}
              onClick={() => setMode('still')}
              aria-selected={!isMovie}
            >
              <Camera size={15}/> 静态照片 <span>36 槽</span>
            </button>
            <button
              type="button"
              className={`fn-seg-btn ${isMovie ? 'active' : ''}`}
              onClick={() => setMode('movie')}
              aria-selected={isMovie}
            >
              <Video size={15}/> 视频录像 <span>36 槽</span>
            </button>
          </div>

          <div className="fn-page-switch" role="tablist" aria-label="Fn 页码">
            {[0, 1, 2].map(pi => {
              const filled = currentPages[pi].filter(v => v !== FN3_EMPTY_SLOT).length;
              return (
                <button
                  key={pi}
                  type="button"
                  className={`fn-page-btn ${page === pi ? 'active' : ''}`}
                  onClick={() => setPage(pi)}
                  aria-selected={page === pi}
                >
                  Fn {pi + 1}/3 <small>{filled}/12</small>
                </button>
              );
            })}
          </div>
        </div>

        {/* Authentic Sony A7R5 Fn Screen Mockup */}
        <div className="fn-camera-screen">
          <div className="fn-screen-top">
            <span className="fn-screen-badge">
              {isMovie ? 'MOVIE' : 'STILL'} · 第 {page + 1} 页 · 槽位 {selectedSlot + 1}
              {page === 0 && !cfg.page1Override ? '（当前已勾选保留机身原厂第 1 页）' : ''}
            </span>
            <h2 className="fn-screen-title">
              {activeItem ? activeItem.zh : `Slot 0x${activeSlotVal.toString(16)}`}
              {activeItem?.custom && <span className="fn-custom-pill">魔改图标</span>}
            </h2>
            <p className="fn-screen-sub">
              {activeItem ? `${activeItem.en} · 0x${activeSlotVal.toString(16).padStart(3, '0')}` : ''}
              {' · '}拖动磁贴可调整顺序，点击右侧目录即可写入当前高亮橙色槽位
            </p>
          </div>

          <DndContext sensors={sensors} collisionDetection={closestCenter} onDragEnd={handleDragEnd}>
            <SortableContext items={tileIds} strategy={rectSortingStrategy}>
              <div className={`fn-grid ${page === 0 && !cfg.page1Override ? 'is-dimmed' : ''}`}>
                {currentSlots.map((sv, idx) => (
                  <FnTile
                    key={tileIds[idx]}
                    id={tileIds[idx]}
                    slotIndex={idx}
                    slotVal={sv}
                    item={itemBySlot.get(sv)}
                    active={selectedSlot === idx}
                    onSelect={() => setSelectedSlot(idx)}
                    onClear={() => clearSlot(idx)}
                  />
                ))}
              </div>
            </SortableContext>
          </DndContext>

          <div className="fn-screen-footer">
            <span className="fn-footer-pill">Fn {page + 1}/3</span>
            <span className="fn-footer-hint">左右滑动 / 🗑 切页 · 点击高亮槽位 · 拖动排序</span>
            <span className="fn-footer-hint">MENU ↩</span>
          </div>
        </div>

        {/* Page 1 override option + Presets + Export Actions */}
        <div className="fn-controls-grid">
          <label className="fn-override-toggle">
            <input
              type="checkbox"
              checked={cfg.page1Override}
              onChange={e => setCfg(prev => ({...prev, page1Override: e.target.checked}))}
            />
            <div>
              <strong>同时应用第 1 页配置（全部 3 页 36 槽均由本配置台接管）</strong>
              <small>勾选后第 1–3 页全量按本页编排生效（不改动索尼原厂 NVRAM，清空即可无损还原）；取消则保留相机原厂第 1 页、仅生效第 2/3 页。</small>
            </div>
          </label>

          <div className="fn-preset-bar">
            <span className="fn-preset-label"><Sparkles size={14}/> 一键预设：</span>
            {Object.values(FN_PRESETS).map(p => (
              <Button key={p.id} variant="outline" size="sm" onClick={() => applyPreset(p.id)} title={p.description}>
                {p.label}
              </Button>
            ))}
            <Button variant="ghost" size="sm" onClick={copyPageAcrossMode} title="把当前页 12 槽同步到照片/视频另一侧">
              <ArrowLeftRight size={14}/> 同步当前页至{isMovie ? '照片' : '视频'}
            </Button>
          </div>

          <div className="fn-export-bar">
            <Button onClick={exportBin} className="fn-export-primary">
              <Download size={17}/> 下载 FN3CFG.BIN（3 页 36 槽）
            </Button>
            <input
              ref={fileInputRef}
              type="file"
              accept=".bin,.BIN"
              hidden
              onChange={e => { importBin(e.target.files?.[0]); e.target.value = ''; }}
            />
            <Button variant="outline" onClick={() => fileInputRef.current?.click()}>
              <Upload size={15}/> 导入已有 FN3CFG.BIN
            </Button>
            <Button variant="ghost" onClick={exportReset} title="下载 0 字节清空文件，冷启动清除 eMMC 恢复默认">
              <RotateCcw size={15}/> 下载重置档
            </Button>
          </div>

          <p className="fn-install-hint">
            <Layers size={14}/>
            <span>
              <b>安装方式：</b>将下载的 <code>FN3CFG.BIN</code>（320 字节）放入 SD 卡根目录后<b>关机再开机（冷启动）</b>，Ver. 4.17+ 固件会自动校验 CRC32 与原厂槽位白名单并写入机内 eMMC，导入后可删除卡上文件。
            </span>
          </p>
        </div>
      </section>

      {/* Right / Bottom Option Catalog Picker */}
      <aside className="catalog-panel fn-picker" aria-label="可用 Fn 菜单功能目录">
        <div className="panel-title">
          <div>
            <div className="panel-kicker"><Grid3x3 size={15}/> 写入第 {page + 1} 页 · 槽位 {selectedSlot + 1}</div>
            <h2>可选菜单项（{filteredItems.length}）</h2>
          </div>
          <Button variant="ghost" size="sm" onClick={() => assignSlot(FN3_EMPTY_SLOT)}>
            设为空槽
          </Button>
        </div>

        <label className="search-field fn-search">
          <Search size={16}/>
          <input
            type="search"
            value={query}
            onChange={e => setQuery(e.target.value)}
            placeholder="搜索中文 / 英文 / ID（如 UHDR、波形、ISO）"
            aria-label="搜索 Fn 功能"
          />
        </label>

        <div className="fn-group-pills" role="tablist" aria-label="功能分类">
          <button
            type="button"
            className={`fn-pill ${!group ? 'active' : ''}`}
            onClick={() => setGroup('')}
          >
            全部 <span>{modeItems.length}</span>
          </button>
          {groupedItems.map(([gName, arr]) => (
            <button
              key={gName}
              type="button"
              className={`fn-pill ${group === gName ? 'active' : ''} ${gName === '魔改独家功能' ? 'is-gold' : ''}`}
              onClick={() => setGroup(gName)}
            >
              {gName} <span>{arr.length}</span>
            </button>
          ))}
        </div>

        <ul className="fn-option-list">
          {filteredItems.map(it => {
            const placed = placedMap.get(it.slot) || [];
            const isCurrent = activeSlotVal === it.slot;
            const iconSrc = it.iconKey ? fnCatalog.customIcons[it.iconKey] : null;
            return (
              <li key={it.slot}>
                <button
                  type="button"
                  className={`fn-option-row ${isCurrent ? 'is-current' : ''} ${it.custom ? 'is-custom' : ''}`}
                  onClick={() => assignSlot(it.slot)}
                >
                  <span className="fn-option-thumb">
                    {iconSrc ? (
                      <img src={iconSrc} alt="" draggable={false}/>
                    ) : (
                      <span>{it.short}</span>
                    )}
                  </span>
                  <span className="fn-option-meta">
                    <strong>{it.zh}</strong>
                    <small>{it.en} · <code>0x{it.slot.toString(16).padStart(3, '0')}</code></small>
                  </span>
                  <span className="fn-option-status">
                    {isCurrent ? (
                      <span className="fn-tag is-active"><Check size={12}/> 当前</span>
                    ) : placed.length > 0 ? (
                      <span className="fn-tag">{placed[0]}</span>
                    ) : (
                      <span className="fn-tag is-add">填入</span>
                    )}
                  </span>
                </button>
              </li>
            );
          })}
          {!filteredItems.length && (
            <li className="empty-state">没有匹配的{isMovie ? '视频' : '照片'} Fn 菜单项。</li>
          )}
        </ul>
      </aside>
    </div>
  );
}
