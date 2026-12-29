// agent_bridge.js — Live MCP / Python SDK editorAgent command dispatcher.
// Keeps revision-gated state reads, non-destructive preview trials, history, masks,
// presets, virtual copies, catalog metadata, EXIF, culling, sync, and batch export cleanly modularized.
window.KomaAgentBridge = {
  create(ctx) {
    return function editorAgent({ name, arguments: args, profile, photoId }) {
      const {
        state, lib, btnCompare, gradeUI, photoUI,
        getRevision, getHistoryMeta, getActiveGesture, typingText,
        serializeEdit, defaultGrading, newMount, applyFilmSelection, supportsPortraScan,
        setGridMode, selectPhotoById, applySplitVisual, historyStep, flushSaveEdit,
        finishCurrentEdit, rememberEdit, applySavedEditToUI, requestDevelop, renderVariantBar,
        startVariantCompare, clearVariantCompareUI,
        stageProposal, getProposalState, clearProposalForCommit,
      } = ctx;

      const fail = (code, message) => ({ ok: false, error: { code, message } });
      const conflict = () => fail("stale_revision", "The photo or edit changed. Read koma_editor_state again.");

      if (name === "koma_editor_photos") {
        const start = args.offset || 0;
        const photos = lib.photos.slice(start, start + 100).map((p) => ({
          photoId: p.id, filename: p.filename, online: p.exists !== false,
        }));
        return { ok: true, photos, ...(start + 100 < lib.photos.length ? { nextOffset: start + 100 } : {}) };
      }

      const editRevision = getRevision();
      if (state.loadingPhotoId) return fail("editor_busy", "Wait for the photo to load.");
      if (name === "koma_editor_state" && !state.hasPhoto) return { ok: true, photoId: null, revision: editRevision };
      if (name !== "koma_editor_state" && args.revision !== editRevision) return conflict();
      if (state.hasPhoto && photoId !== state.photoId) return conflict();

      const result = () => {
        const { canUndo, canRedo } = getHistoryMeta();
        return {
          ok: true, photoId: state.photoId, filename: state.fileName,
          revision: getRevision(), canUndo, canRedo,
        };
      };

      if (name === "koma_editor_state") {
        const edit = serializeEdit();
        for (const mask of edit.grading.masks) delete mask.raster;
        const pstate = getProposalState ? getProposalState() : {};
        return {
          ...result(),
          edit,
          ...(pstate.pendingProposal ? { pendingProposal: pstate.pendingProposal } : {}),
          ...(pstate.lastProposalDecision ? { lastProposalDecision: pstate.lastProposalDecision } : {}),
        };
      }
      if (getActiveGesture() || typingText() || state.catalogOpen || state.spaceHeld) {
        return fail("editor_busy", "Finish the active gesture, text edit or film picker first.");
      }
      if (name === "koma_editor_select") {
        if (!lib.photos.some((p) => p.id === args.photoId && p.exists !== false)) {
          return fail("photo_unavailable", "Choose an online photo from koma_editor_photos.");
        }
        if (lib.gridMode) setGridMode(false);
        if (state.photoId === args.photoId) return result();
        selectPhotoById(args.photoId);
        return { ok: true, loadingPhotoId: args.photoId };
      }

      // Catalog-level tools that work even in Grid / Light Table / empty-selection views
      if (name === "koma_editor_meta") {
        if (args.photoIds) {
          for (const pid of args.photoIds) {
            if (!lib.photos.some((p) => p.id === pid)) {
              return fail("photo_unavailable", "All photoIds must be known library photos from koma_editor_photos.");
            }
          }
        }
        return { ...result(), metaPayload: args };
      }
      if (name === "koma_editor_exif") {
        const targetId = args.photoId || state.photoId;
        if (!targetId || (args.photoId && !lib.photos.some((p) => p.id === targetId))) {
          return fail("photo_unavailable", "Unknown photoId.");
        }
        return { ...result(), exifPayload: { photoId: targetId } };
      }
      if (name === "koma_editor_batch_export") {
        const seen = new Set();
        const targetIds = [];
        for (const pid of (args.photoIds || [])) {
          if (seen.has(pid)) continue;
          seen.add(pid);
          if (!lib.photos.some((p) => p.id === pid && p.exists !== false)) {
            return fail("photo_unavailable", "All photoIds must be online photos from koma_editor_photos.");
          }
          targetIds.push(pid);
        }
        if (state.hasPhoto) flushSaveEdit();
        return {
          ...result(),
          batchExportPayload: {
            photoIds: targetIds,
            format: args.format || "jpg",
            prefix: args.prefix || "",
            suffix: args.suffix || "",
            includeAllVariants: !!args.includeAllVariants,
            variantIds: Array.isArray(args.variantIds) ? args.variantIds : null,
            exportOptions: args.exportOptions || {},
          },
        };
      }
      if (name === "koma_editor_cull") {
        const seen = new Set();
        const targetIds = [];
        for (const pid of (args.photoIds || [])) {
          if (seen.has(pid)) continue;
          seen.add(pid);
          if (!lib.photos.some((p) => p.id === pid && p.exists !== false)) {
            return fail("photo_unavailable", "All photoIds must be online photos from koma_editor_photos.");
          }
          targetIds.push(pid);
        }
        return {
          ...result(),
          cullPayload: {
            photoIds: targetIds,
            applyRatings: !!args.applyRatings,
            minStarToFavorite: args.minStarToFavorite || 0,
          },
        };
      }
      if (name === "koma_editor_cluster") {
        const seen = new Set();
        const targetIds = [];
        for (const pid of (args.photoIds || [])) {
          if (seen.has(pid)) continue;
          seen.add(pid);
          if (!lib.photos.some((p) => p.id === pid && p.exists !== false)) {
            return fail("photo_unavailable", "All photoIds must be online photos from koma_editor_photos.");
          }
          targetIds.push(pid);
        }
        return {
          ...result(),
          clusterPayload: {
            photoIds: targetIds,
            distanceThreshold: args.distanceThreshold ?? 0.55,
            applyBestPickRatings: !!args.applyBestPickRatings,
            bestPickRating: args.bestPickRating ?? 4,
            favoriteBestPicks: !!args.favoriteBestPicks,
          },
        };
      }

      if (!state.hasPhoto) return fail("no_photo", "Open a photo first.");
      const trial = name === "koma_editor_preview" && (args.edit !== undefined || !!args.resetGrading);
      if ((name === "koma_editor_preview" && !trial) || name === "koma_editor_export" || name === "koma_editor_export_lut") {
        return { ...result(), snapshot: serializeEdit() };
      }
      if (name === "koma_editor_auto_grade") {
        return {
          ...result(),
          autoGradePayload: {
            photoId: state.photoId,
            intent: args.intent || "editorial_film",
            recipeId: args.recipeId || "",
            apply: args.apply !== false,
            propose: !!args.propose,
            snapshot: serializeEdit(),
          },
        };
      }
      if (lib.gridMode) return fail("editor_busy", "Select a photo to leave grid view.");

      if (name === "koma_editor_view") {
        const { panel, index, overlay, compare, split } = args;
        if ((index !== undefined || overlay !== undefined) && panel !== "local") {
          return fail("invalid_arguments", "Choose the local panel to inspect a mask.");
        }
        const layer = state.grading.masks[index ?? 0];
        if (index !== undefined && !layer) return fail("invalid_mask", "Unknown layer index.");
        if (overlay && (!layer?.enabled || !state.grading.enabled || compare)) {
          return fail("invalid_mask", "Overlay requires an active mask and grading, with compare off.");
        }
        if (split !== undefined) state.splitPos = split;
        const showCompare = compare ?? (overlay ? false : state.splitCompare);
        const photoPanel = ["crop", "optics", "repair"].includes(panel);
        // Opening a photo tool exits the previous comparison. Apply an explicit
        // compare request only once, after the tool has established its view.
        if (photoPanel) photoUI.open(panel);
        if ((!photoPanel || compare !== undefined) && showCompare !== state.splitCompare) btnCompare.click();
        if (panel && !photoPanel) {
          const tab = panel === "film" || panel === "mount" ? panel : "color";
          document.querySelector('#tabs-inspector-mode [data-val="' + tab + '"]').click();
          if (tab === "color") document.getElementById("tab-" + panel).click();
          if (panel === "local" && layer) {
            const list = document.getElementById("mask-list");
            list.value = String(index ?? 0);
            list.dispatchEvent(new Event("change"));
            if (overlay) document.getElementById("mask-overlay").click();
          }
        }
        applySplitVisual();
        return {
          ...result(),
          panel: state.inspectorTab,
          ...(state.inspectorTab === "photo" ? { photoTool: photoUI.tool() } : {}),
          compare: state.splitCompare,
          split: state.splitPos,
          overlay: gradeUI.view() >= 32 && gradeUI.view() < 44,
        };
      }

      if (name === "koma_editor_history") {
        const step = args.action === "undo" ? -1 : 1;
        const { canUndo, canRedo } = getHistoryMeta();
        if ((step < 0 && !canUndo) || (step > 0 && !canRedo)) {
          return fail("history_end", "No further history in this direction.");
        }
        gradeUI.leave(false);
        historyStep(step);
        flushSaveEdit();
        return result();
      }

      if (name === "koma_editor_presets") {
        const pr = gradeUI.agentPresets(args);
        if (!pr.ok) return pr;
        if (args.action === "list" || args.action === "save" || args.action === "delete") {
          return { ...result(), ...pr };
        }
        const next = serializeEdit();
        if (pr.lookEdit) {
          const { name: _n, archived: _a, grading, mount, recipeId, ...rest } = pr.lookEdit;
          if (recipeId) {
            const entry = state.catalogById[recipeId];
            applyFilmSelection(next, recipeId, entry?.stockCalibration || "original");
            next.filmDisabled = false;
          }
          Object.assign(next, rest);
          next.enableGrain = Number(next.enableGrain ?? 1);
          if (grading) next.grading = { ...defaultGrading(), masks: next.grading.masks, ...grading, enabled: true };
          if (mount) {
            const base = mount.style && mount.style !== next.mount.style ? newMount(mount.style) : next.mount;
            next.mount = { ...base, ...mount, values: { ...base.values, ...mount.values } };
            next.withMat = 0;
          }
        } else if (pr.gradingOnly) {
          next.grading = pr.gradingOnly;
        }
        if (Array.isArray(next.grading.masks)) {
          next.grading.masks = next.grading.masks.filter((m) => m.kind < 5 || m.raster);
        }
        finishCurrentEdit();
        gradeUI.leave(false);
        applySavedEditToUI(next);
        requestDevelop(true);
        flushSaveEdit();
        return { ...result(), applied: pr.applied, source: pr.source };
      }

      if (name === "koma_editor_sync") {
        const seen = new Set();
        const targetIds = [];
        for (const pid of (args.photoIds || [])) {
          if (seen.has(pid)) continue;
          seen.add(pid);
          if (!lib.photos.some((p) => p.id === pid && p.exists !== false)) {
            return fail("photo_unavailable", "All photoIds must be online photos from koma_editor_photos.");
          }
          if (pid !== state.photoId) targetIds.push(pid);
        }
        if (!targetIds.length) return { ...result(), syncedCount: 0, photoIds: [] };
        const portableEdit = serializeEdit();
        delete portableEdit.corrections;
        delete portableEdit.rawGray;
        return {
          ...result(),
          syncPayload: {
            photoIds: targetIds,
            edit: portableEdit,
            includeFilm: args.includeFilm !== false,
            includeGrading: args.includeGrading !== false,
            includeMasks: !!args.includeMasks,
            includeMount: args.includeMount !== false,
          },
        };
      }

      if (name === "koma_editor_variant") {
        const act = args.action;
        if (act === "list") {
          return {
            ...result(),
            variants: (state.variants || []).map((v) => ({
              variantId: v.id, name: v.name, active: v.id === state.activeVariantId,
            })),
            activeVariantId: state.activeVariantId || null,
            compareVariantId: state.variantCompareId || null,
          };
        }
        if (act === "create") {
          flushSaveEdit();
          const currentEdit = serializeEdit();
          const nextEdit = serializeEdit();
          if (args.edit) {
            const { grading, mount, recipeId, corrections, ...patch } = args.edit;
            if (corrections) nextEdit.corrections = { ...nextEdit.corrections, ...corrections };
            if (grading) Object.assign(nextEdit.grading, grading);
            if (mount) {
              const base = mount.style && mount.style !== nextEdit.mount.style ? newMount(mount.style) : nextEdit.mount;
              nextEdit.mount = { ...base, ...mount, values: { ...base.values, ...mount.values } };
              nextEdit.withMat = 0;
            }
            if (profile) {
              applyFilmSelection(nextEdit, profile.baseRecipeId, profile.stockCalibration);
              nextEdit.filmDisabled = false;
            }
            Object.assign(nextEdit, patch);
            nextEdit.enableGrain = Number(nextEdit.enableGrain);
          }
          const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
          return {
            ...result(),
            variantPayload: {
              action: "create",
              photoId: state.photoId,
              name: args.name || "",
              primaryName: isEn ? "Primary" : "主方案",
              currentEdit,
              edit: nextEdit,
            },
          };
        }
        if (act === "select") {
          const v = (state.variants || []).find((x) => x.id === args.variantId);
          if (!v) return fail("invalid_variant", "Unknown variantId. Call koma_editor_variant(action='list') first.");
          flushSaveEdit();
          state.activeVariantId = v.id;
          finishCurrentEdit();
          gradeUI.leave(false);
          applySavedEditToUI(v.edit || {});
          rememberEdit(true);
          requestDevelop(true);
          flushSaveEdit();
          renderVariantBar();
          return { ...result(), activeVariantId: v.id, name: v.name };
        }
        if (act === "rename") {
          const v = (state.variants || []).find((x) => x.id === args.variantId);
          if (!v || !args.name?.trim()) return fail("invalid_arguments", "Valid variantId and non-empty name required.");
          return { ...result(), variantPayload: { action: "rename", photoId: state.photoId, variantId: v.id, name: args.name.trim() } };
        }
        if (act === "delete") {
          if ((state.variants || []).length <= 1) return fail("invalid_variant", "Cannot delete the only remaining variant.");
          const v = (state.variants || []).find((x) => x.id === args.variantId);
          if (!v) return fail("invalid_variant", "Unknown variantId.");
          return { ...result(), variantPayload: { action: "delete", photoId: state.photoId, variantId: v.id } };
        }
        if (act === "compare") {
          const v = args.variantId
            ? (state.variants || []).find((x) => x.id === args.variantId)
            : (state.variants || []).find((x) => x.id !== state.activeVariantId);
          if (!v) return fail("invalid_variant", "Need another variant to compare. Create a variant first.");
          startVariantCompare(v);
          return { ...result(), compareVariantId: v.id, label: v.name, splitCompare: true };
        }
        if (act === "clearCompare") {
          clearVariantCompareUI(true);
          return { ...result(), compareVariantId: null };
        }
        return fail("invalid_arguments", "Unknown variant action.");
      }

      const next = serializeEdit();
      if (name === "koma_editor_mask") {
        const layers = next.grading.masks;
        const { action, index, mask, changes, to } = args;
        if (action !== "add" && !layers[index]) return fail("invalid_mask", "Unknown layer index.");
        if (action === "add") layers.push(mask);
        else if (action === "update") Object.assign(layers[index], changes);
        else if (action === "remove") layers.splice(index, 1);
        else if (!layers[to]) return fail("invalid_mask", "Invalid destination index.");
        else layers.splice(to, 0, layers.splice(index, 1)[0]);
      } else if (name === "koma_editor_apply" || trial) {
        const { grading, mount, recipeId, corrections, ...patch } = args.edit || {};
        if (corrections) next.corrections = { ...next.corrections, ...corrections };
        if (args.resetGrading) next.grading = defaultGrading();
        if (grading) Object.assign(next.grading, grading);
        if (mount) {
          const base = mount.style && mount.style !== next.mount.style ? newMount(mount.style) : next.mount;
          next.mount = { ...base, ...mount, values: { ...base.values, ...mount.values } };
          next.withMat = 0;
        }
        if (profile) {
          applyFilmSelection(next, profile.baseRecipeId, profile.stockCalibration);
          next.filmDisabled = false;
        }
        Object.assign(next, patch);
        if (patch.rawGray?.length && (!state.isRaw || next.filmDisabled || next.renderVersion < 7)) {
          return fail("invalid_edit", "Gray card requires a RAW photo with film enabled and renderer v7 or newer.");
        }
        next.enableGrain = Number(next.enableGrain);
        if (patch.scannerHead && patch.scannerHead !== "stock") {
          const film = state.catalogById[next.recipeId];
          if (next.renderVersion < 6 || next.outputMode || !film || film.is_bw || film.is_positive || film.cinema_print ||
              (patch.scannerHead === "portraScan1" && !supportsPortraScan(next))) {
            return fail("invalid_edit", "Scanner unavailable for this film, version or output.");
          }
        }
      } else {
        return fail("invalid_call", "Unknown editor command.");
      }

      const layers = next.grading.masks;
      let points = 0;
      for (const m of layers) {
        if ((m.kind === 1 && m.x === m.u && m.y === m.v) || (m.kind === 2 && (!m.u || !m.v)) ||
            (m.kind === 3 && m.low > m.high) || (m.kind >= 5 && !m.raster)) {
          return fail("invalid_mask", "Invalid mask geometry or missing segmentation.");
        }
        for (const stroke of m.strokes) points += stroke.points.length;
      }
      if (layers.length > 12 || points > 16000) return fail("invalid_mask", "Limit: 12 masks and 16000 points.");
      if (trial) return { ...result(), snapshot: next };
      if (name === "koma_editor_apply" && args.mode === "propose" && stageProposal) {
        const staged = stageProposal({
          title: args.proposalTitle || "",
          summary: args.proposalSummary || "",
          nextEdit: next,
        });
        return { ...result(), proposed: true, pendingProposal: staged };
      }
      if (clearProposalForCommit) clearProposalForCommit();
      finishCurrentEdit();
      gradeUI.leave(false);
      applySavedEditToUI(next);
      requestDevelop(true);
      flushSaveEdit();
      return result();
    };
  },
};
