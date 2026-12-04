/* Flux Motion → Motion Graphics Template builder (Adobe After Effects).
 * The exporter prepends `var FXM_SCENE = {...};` to this file. */
(function (S) {
    var CONTROLS = "Color Controls";
    var notes = [];

    function writeResult(lines) {
        var file = new File(S.resultPath);
        file.encoding = "UTF-8";
        if (file.open("w")) {
            file.write(lines.join("\n"));
            file.close();
        }
    }

    function canWriteFiles() {
        try {
            return app.preferences.getPrefAsLong("Main Pref Section",
                "Pref_SCRIPTING_FILE_NETWORK_SECURITY") === 1;
        } catch (e) {
            return true;
        }
    }

    function quote(name) {
        return "\"" + name + "\"";
    }

    function layerRef(name) {
        return "thisComp.layer(" + quote(name) + ")";
    }

    function transformOf(layer) {
        return layer.property("ADBE Transform Group");
    }

    function addEffect(layer, matchName, name) {
        var parade = layer.property("ADBE Effect Parade");
        var effect = parade.addProperty(matchName);
        if (name) {
            effect.name = name;
        }
        return parade.property(effect.propertyIndex);
    }

    function interpolation(code) {
        if (code === "b") {
            return KeyframeInterpolationType.BEZIER;
        }
        if (code === "h") {
            return KeyframeInterpolationType.HOLD;
        }
        return KeyframeInterpolationType.LINEAR;
    }

    function ease(speed, influence) {
        return new KeyframeEase(speed || 0, Math.min(100, Math.max(0.1, influence || 33.333)));
    }

    /* Applies interpolation to a key. `parts` holds one key description per
     * property dimension. */
    function shapeKey(property, index, parts) {
        var count = property.keyInTemporalEase(index).length;
        var into = [], outOf = [], d, part;
        for (d = 0; d < count; d++) {
            part = parts[Math.min(d, parts.length - 1)];
            into.push(ease(part["is"], part.ii));
            outOf.push(ease(part.os, part.oi));
        }
        property.setTemporalEaseAtKey(index, into, outOf);
        var inType = interpolation(parts[0].i);
        if (inType === KeyframeInterpolationType.HOLD) {
            inType = KeyframeInterpolationType.LINEAR;
        }
        property.setInterpolationTypeAtKey(index, inType, interpolation(parts[0].o));
    }

    function applyTrack(property, track) {
        if (!track.keys) {
            property.setValue(track.v);
            return;
        }
        var i, key;
        for (i = 0; i < track.keys.length; i++) {
            property.setValueAtTime(track.keys[i].t, track.keys[i].v);
        }
        for (i = 0; i < track.keys.length; i++) {
            key = track.keys[i];
            shapeKey(property, property.nearestKeyIndex(key.t), [key]);
        }
    }

    function valueAt(track, time) {
        if (!track.keys) {
            return track.v;
        }
        var keys = track.keys, i;
        if (time <= keys[0].t) {
            return keys[0].v;
        }
        for (i = 1; i < keys.length; i++) {
            if (time <= keys[i].t) {
                return keys[i - 1].v + (keys[i].v - keys[i - 1].v) *
                    (time - keys[i - 1].t) / (keys[i].t - keys[i - 1].t);
            }
        }
        return keys[keys.length - 1].v;
    }

    function applyScale(property, trackX, trackY, factorX, factorY) {
        function scaled(track, factor) {
            if (!track.keys) {
                return { v: track.v * factor };
            }
            var keys = [], i, k, copy, name;
            for (i = 0; i < track.keys.length; i++) {
                k = track.keys[i];
                copy = {};
                for (name in k) {
                    copy[name] = k[name];
                }
                copy.v *= factor;
                if (copy.os !== undefined) {
                    copy.os *= factor;
                }
                if (copy["is"] !== undefined) {
                    copy["is"] *= factor;
                }
                keys.push(copy);
            }
            /* An axis that never moves must not dictate the other axis' key
             * times or interpolation. */
            for (i = 1; i < keys.length; i++) {
                if (Math.abs(keys[i].v - keys[0].v) > 0.0001) {
                    return { keys: keys };
                }
            }
            return { v: keys[0].v };
        }
        var x = scaled(trackX, factorX), y = scaled(trackY, factorY);
        if (!x.keys && !y.keys) {
            property.setValue([x.v, y.v]);
            return;
        }
        var times = [], seen = {}, i, t;
        function collect(track) {
            var j;
            for (j = 0; track.keys && j < track.keys.length; j++) {
                if (!seen[track.keys[j].t.toFixed(4)]) {
                    seen[track.keys[j].t.toFixed(4)] = true;
                    times.push(track.keys[j].t);
                }
            }
        }
        collect(x);
        collect(y);
        times.sort(function (a, b) { return a - b; });
        for (i = 0; i < times.length; i++) {
            property.setValueAtTime(times[i], [valueAt(x, times[i]), valueAt(y, times[i])]);
        }
        function keyAt(track, time) {
            var j;
            for (j = 0; track.keys && j < track.keys.length; j++) {
                if (Math.abs(track.keys[j].t - time) < 0.0001) {
                    return track.keys[j];
                }
            }
            return null;
        }
        var flat = { i: "l", o: "l" };
        for (i = 0; i < times.length; i++) {
            t = times[i];
            var kx = keyAt(x, t), ky = keyAt(y, t);
            if ((x.keys && !kx) || (y.keys && !ky)) {
                continue; /* differing key times stay linear */
            }
            var still = kx || ky;
            var rest = { i: still.i, o: still.o, os: 0, oi: still.oi, ii: still.ii };
            rest["is"] = 0;
            shapeKey(property, property.nearestKeyIndex(t),
                [kx || rest, ky || rest, flat]);
        }
    }

    function applyTransform(layer, item, factorX, factorY) {
        var group = transformOf(layer);
        var position = group.property("ADBE Position");
        position.dimensionsSeparated = true;
        applyTrack(transformOf(layer).property("ADBE Position_0"), item.transform.x);
        applyTrack(transformOf(layer).property("ADBE Position_1"), item.transform.y);
        applyScale(transformOf(layer).property("ADBE Scale"),
            item.transform.scaleX, item.transform.scaleY, factorX || 1, factorY || 1);
        applyTrack(transformOf(layer).property("ADBE Rotate Z"), item.transform.rotation);
    }

    function setTiming(layer, item) {
        var frame = 1 / S.fps;
        layer.inPoint = item["in"];
        layer.outPoint = Math.max(item["in"] + frame, item.out);
    }

    function newNull(comp, name) {
        var layer = comp.layers.addNull(S.duration);
        layer.name = name;
        transformOf(layer).property("ADBE Anchor Point").setValue([0, 0]);
        return layer;
    }

    /* ── Colours ─────────────────────────────────────────────────── */

    var controls = null;
    var controlNames = {};
    var controlOrder = [];

    function colorExpression(color, layerName) {
        var key = [Math.round(color[0] * 255), Math.round(color[1] * 255),
            Math.round(color[2] * 255)].join("_");
        if (!controlNames[key]) {
            var base = layerName + " Color", name = base, i = 2;
            while (controls.property("ADBE Effect Parade").property(name)) {
                name = base + " " + (i++);
            }
            var effect = addEffect(controls, "ADBE Color Control", name);
            effect.property(1).setValue(color);
            controlNames[key] = name;
            controlOrder.push(name);
        }
        return layerRef(CONTROLS) + ".effect(" + quote(controlNames[key]) + ")(1)";
    }

    function applyColorKeys(property, keys) {
        var i;
        for (i = 0; i < keys.length; i++) {
            property.setValueAtTime(keys[i].t, keys[i].v);
        }
    }

    /* ── Effects shared by every visual layer ────────────────────── */

    function addBlur(layer, item) {
        if (!item.blur) {
            return;
        }
        var effect = addEffect(layer, "ADBE Gaussian Blur 2", "Transition Blur");
        applyTrack(effect.property("ADBE Gaussian Blur 2-0001"), item.blur);
    }

    /* Wipes are masks in layer space, sized from the live content so they
     * keep covering text that is edited in Premiere. */
    function addWipes(layer, item, bounds) {
        if (!item.wipes) {
            return;
        }
        var i;
        for (i = 0; i < item.wipes.length; i++) {
            var wipe = item.wipes[i];
            var sliderName = "Wipe Reveal " + (i + 1);
            var slider = addEffect(layer, "ADBE Slider Control", sliderName);
            applyTrack(slider.property(1), wipe.reveal);
            var masks = layer.property("ADBE Mask Parade");
            var mask = masks.addProperty("ADBE Mask Atom");
            mask.maskMode = i === 0 ? MaskMode.ADD : MaskMode.INTERSECT;
            var lines = [
                bounds,
                "var p = Math.max(0, Math.min(1, effect(" + quote(sliderName) + ")(1) / 100));",
                "var m = 2;",
                "var x1 = b[0] - m, y1 = b[1] - m, x2 = b[0] + b[2] + m, y2 = b[1] + b[3] + m;",
                "var w = x2 - x1, h = y2 - y1;"
            ];
            if (wipe.from === "left") {
                lines.push("x2 = x1 + w * p;");
            } else if (wipe.from === "right") {
                lines.push("x1 = x2 - w * p;");
            } else if (wipe.from === "top") {
                lines.push("y2 = y1 + h * p;");
            } else {
                lines.push("y1 = y2 - h * p;");
            }
            lines.push("createPath([[x1, y1], [x2, y1], [x2, y2], [x1, y2]], [], [], true);");
            mask.property("ADBE Mask Shape").expression = lines.join("\n");
            if (wipe.softness > 0) {
                var feather = wipe.softness * 120;
                mask.property("ADBE Mask Feather").setValue([feather, feather]);
            }
        }
    }

    function addShadow(layer, item) {
        if (!item.shadow) {
            return;
        }
        var s = item.shadow;
        var effect = addEffect(layer, "ADBE Drop Shadow", "Drop Shadow");
        effect.property("ADBE Drop Shadow-0001").setValue(s.color);
        effect.property("ADBE Drop Shadow-0002").setValue(Math.max(0, Math.min(255, s.opacity * 255)));
        effect.property("ADBE Drop Shadow-0003").setValue(s.angle);
        effect.property("ADBE Drop Shadow-0004").setValue(s.distance);
        effect.property("ADBE Drop Shadow-0005").setValue(s.softness);
    }

    /* ── Shapes ──────────────────────────────────────────────────── */

    function newShapeGroup(layer) {
        var root = layer.property("ADBE Root Vectors Group");
        var group = root.addProperty("ADBE Vector Group");
        return root.property(group.propertyIndex).property("ADBE Vectors Group");
    }

    function buildShape(comp, item) {
        var shape = item.shape;
        var layer = comp.layers.addShape();
        layer.name = item.name;
        setTiming(layer, item);
        var vectors = newShapeGroup(layer);
        var bounds;
        if (shape.kind === "rect" || shape.kind === "ellipse") {
            var rect = shape.kind === "rect";
            var path = vectors.addProperty(rect ? "ADBE Vector Shape - Rect" : "ADBE Vector Shape - Ellipse");
            path.property(rect ? "ADBE Vector Rect Size" : "ADBE Vector Ellipse Size").setValue(shape.size);
            path.property(rect ? "ADBE Vector Rect Position" : "ADBE Vector Ellipse Position").setValue(shape.center);
            if (rect && shape.radius > 0) {
                path.property("ADBE Vector Rect Roundness").setValue(shape.radius);
            }
            if (shape.sizeX) {
                var sizeName = rect ? "ADBE Vector Rect Size" : "ADBE Vector Ellipse Size";
                applyScale(path.property(sizeName), shape.sizeX, shape.sizeY, 1, 1);
                path.property(rect ? "ADBE Vector Rect Position" : "ADBE Vector Ellipse Position").expression =
                    "var s = thisProperty.propertyGroup(1)(\"" + sizeName + "\");\n[s[0] * " +
                    shape.centerFactor[0] + ", s[1] * " + shape.centerFactor[1] + "];";
            }
        } else {
            var i, j;
            for (i = 0; i < shape.contours.length; i++) {
                var contour = shape.contours[i];
                var geometry = new Shape();
                var vertices = [], into = [], outOf = [];
                for (j = 0; j < contour.v.length; j++) {
                    vertices.push(contour.v[j]);
                    into.push(contour.i[j]);
                    outOf.push(contour.o[j]);
                }
                geometry.vertices = vertices;
                geometry.inTangents = into;
                geometry.outTangents = outOf;
                geometry.closed = contour.closed;
                var group = vectors.addProperty("ADBE Vector Shape - Group");
                group.property("ADBE Vector Shape").setValue(geometry);
            }
        }
        bounds = "var r = sourceRectAtTime(time, false);\nvar b = [r.left, r.top, r.width, r.height];";
        if (item.stroke) {
            var stroke = vectors.addProperty("ADBE Vector Graphic - Stroke");
            stroke.property("ADBE Vector Stroke Width").setValue(item.stroke.width);
            stroke.property("ADBE Vector Stroke Color").setValue(item.stroke.color);
        }
        if (shape.fill) {
            var fill = vectors.addProperty("ADBE Vector Graphic - Fill");
            fill.property("ADBE Vector Fill Opacity").setValue(shape.fillAlpha * 100);
            fill.property("ADBE Vector Fill Color").setValue(shape.fill);
            if (shape.fillKeys) {
                /* An animated colour keeps its keys instead of a control. */
                applyColorKeys(vectors.property("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color"),
                    shape.fillKeys);
            } else if (!shape.gradient) {
                vectors.property("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").expression =
                    colorExpression(shape.fill, item.name);
            }
        }
        applyTransform(layer, item);
        if (shape.gradient) {
            var g = shape.gradient;
            var ramp = addEffect(layer, "ADBE Ramp", "Gradient");
            ramp.property("ADBE Ramp-0002").setValue(g.startColor);
            ramp.property("ADBE Ramp-0004").setValue(g.endColor);
            ramp.property("ADBE Ramp-0005").setValue(g.radial ? 2 : 1);
            ramp.property("ADBE Ramp-0001").expression = "toComp([" + g.start[0] + ", " + g.start[1] + "])";
            ramp.property("ADBE Ramp-0003").expression = "toComp([" + g.end[0] + ", " + g.end[1] + "])";
        }
        addWipes(layer, item, bounds);
        addBlur(layer, item);
        addShadow(layer, item);
        return layer;
    }

    /* ── Text ────────────────────────────────────────────────────── */

    /* Some fonts decorate their names with symbols ("☞ Bold"), which After
     * Effects neither matches nor accepts in a PostScript name. */
    function plainName(name) {
        return String(name || "").replace(/[^\x20-\x7E]/g, "").replace(/^\s+|\s+$/g, "");
    }

    function findFont(text) {
        var family = plainName(text.family), style = plainName(text.style);
        var fallback = family.replace(/\s/g, "") +
            (style && style !== "Regular" ? "-" + style.replace(/\s/g, "") : "");
        var styles = [text.style, style, text.bold ? "Bold" : "Regular", "Regular"];
        var i, found;
        try {
            for (i = 0; app.fonts && i < styles.length; i++) {
                /* An exact PostScript match of the authored style beats a
                 * substitute style of the family. */
                if (i === 2) {
                    found = app.fonts.getFontsByPostScriptName(fallback);
                    if (found && found.length) {
                        return found[0].postScriptName;
                    }
                }
                if (!styles[i]) {
                    continue;
                }
                found = app.fonts.getFontsByFamilyNameAndStyleName(text.family, styles[i]);
                if (found && found.length) {
                    return found[0].postScriptName;
                }
            }
        } catch (e) {}
        notes.push("Font lookup failed for " + text.family + " " + text.style + ".");
        return fallback;
    }

    /* Where After Effects put the first baseline, in layer space: x is the
     * point the paragraph is aligned to. */
    function textOrigin(source, justify) {
        var origin = { x: 0, y: 0, lines: 0 };
        try {
            var locs = source.value.baselineLocs;
            if (locs && locs.length >= 4 && Math.abs(locs[1]) < 100000 && Math.abs(locs[0]) < 100000) {
                origin.x = justify === 1 ? (locs[0] + locs[2]) / 2 : (justify === 2 ? locs[2] : locs[0]);
                origin.y = locs[1];
                origin.lines = locs.length / 4;
                return origin;
            }
        } catch (e) {}
        notes.push("This After Effects version does not report text baselines; check the text positions.");
        return origin;
    }

    function justification(text) {
        if (text.justifyAll) {
            return text.justify === 1 ? ParagraphJustification.FULL_JUSTIFY_LASTLINE_CENTER :
                (text.justify === 2 ? ParagraphJustification.FULL_JUSTIFY_LASTLINE_RIGHT
                                    : ParagraphJustification.FULL_JUSTIFY_LASTLINE_LEFT);
        }
        return text.justify === 1 ? ParagraphJustification.CENTER_JUSTIFY :
            (text.justify === 2 ? ParagraphJustification.RIGHT_JUSTIFY
                                : ParagraphJustification.LEFT_JUSTIFY);
    }

    function buildText(comp, item) {
        var text = item.text;
        var content = text.content.replace(/\n/g, "\r");
        var layer = text.boxed ? comp.layers.addBoxText([text.boxWidth, text.boxHeight])
                               : comp.layers.addText(content);
        layer.name = item.name;
        setTiming(layer, item);

        var source = layer.property("ADBE Text Properties").property("ADBE Text Document");
        var doc = source.value;
        doc.resetCharStyle();
        doc.resetParagraphStyle();
        doc.text = content;
        try {
            doc.font = findFont(text);
        } catch (e) {
            notes.push("Font " + text.family + " " + text.style + " of \"" + item.name +
                "\" was replaced by the After Effects default.");
        }
        doc.fontSize = text.size;
        doc.applyFill = true;
        doc.fillColor = text.color;
        doc.applyStroke = !!item.stroke;
        if (item.stroke) {
            doc.strokeColor = item.stroke.color;
            doc.strokeWidth = item.stroke.width;
            doc.strokeOverFill = false;
        }
        doc.tracking = Math.round(text.tracking);
        doc.justification = justification(text);
        if (text.leading > 0) {
            doc.autoLeading = false;
            doc.leading = text.leading;
        }
        if (text.allCaps) {
            try {
                doc.fontCapsOption = FontCapsOption.FONT_ALL_CAPS;
            } catch (e) {
                doc.text = content.toUpperCase();
            }
        }
        source.setValue(doc);
        layer.name = item.name;

        /* Box text must wrap like Flux does; otherwise its line breaks are
         * written into the text. */
        var origin = textOrigin(source, text.justify);
        if (text.boxed && origin.lines && origin.lines !== text.lines) {
            doc = source.value;
            doc.text = text.wrapped.replace(/\n/g, "\r");
            doc.boxTextSize = [text.boxWidth * 1.25, text.boxHeight];
            source.setValue(doc);
            origin = textOrigin(source, text.justify);
        }
        /* (offX, offY): Flux layer-local position of the AE layer origin,
         * chosen so that both first baselines coincide. */
        var offX = text.x - origin.x;
        var offY = text.baseline - origin.y;
        var ink = layer.sourceRectAtTime(0, false);
        applyTransform(layer, item);
        var anchor = transformOf(layer).property("ADBE Anchor Point");
        anchor.setValue([-offX, -offY]);
        if (text.rise > 0 && !(text.fitWidth > 0)) {
            /* Keeps the vertical alignment when lines are added or removed. */
            anchor.expression = [
                "var r = sourceRectAtTime(time, false);",
                "var n = Math.round((r.height - " + ink.height + ") / " + text.leading + ");",
                "[value[0], value[1] + n * " + (text.leading * text.rise) + "];"
            ].join("\n");
        }
        var squeeze = "var k = r.width > " + text.fitWidth + " ? " + text.fitWidth + " / r.width : 1;";
        if (text.fitWidth > 0) {
            transformOf(layer).property("ADBE Scale").expression = [
                "var r = sourceRectAtTime(time, false);",
                squeeze,
                "[value[0] * k, value[1]];"
            ].join("\n");
            /* Squeezes towards the point the text is aligned to. */
            anchor.expression = [
                "var r = sourceRectAtTime(time, false);",
                squeeze,
                "[value[0] / k, value[1]];"
            ].join("\n");
        }

        if (!item.stroke) {
            var tint = addEffect(layer, "ADBE Fill", "Text Color");
            tint.property("ADBE Fill-0002").setValue(text.color);
            if (text.colorKeys) {
                applyColorKeys(tint.property("ADBE Fill-0002"), text.colorKeys);
            } else {
                tint.property("ADBE Fill-0002").expression = colorExpression(text.color, item.name);
            }
        }

        var bg = text.background;
        var bounds;
        var gapLeft = 0, gapWidth = 0;
        if (bg) {
            /* The authored plate matches Flux's text box exactly and then
             * grows and shrinks with the glyphs. */
            if (bg.followText && ink.width > 0) {
                gapLeft = ink.left - (bg.left - offX) - bg.padLeft;
                gapWidth = bg.width - ink.width - bg.padLeft - bg.padRight;
            }
            var top = bg.top - offY;
            var horizontal = bg.followText
                ? "var x = r.left - " + (bg.padLeft + gapLeft) + ", w = r.width + " +
                    (bg.padLeft + bg.padRight + gapWidth) + ";"
                : "var x = " + (bg.left - offX) + ", w = " + bg.width + ";";
            bounds = "var r = sourceRectAtTime(time, false);\n" + horizontal +
                "\nvar b = [x, " + top + ", w, " + bg.height + "];";
        } else {
            bounds = "var r = sourceRectAtTime(time, false);\nvar b = [r.left, r.top, r.width, r.height];";
        }
        addWipes(layer, item, bounds);
        addBlur(layer, item);
        addShadow(layer, item);

        var plate = null;
        if (bg) {
            plate = comp.layers.addShape();
            plate.name = item.name + " Plate";
            setTiming(plate, item);
            var vectors = newShapeGroup(plate);
            vectors.addProperty("ADBE Vector Shape - Rect");
            var fill = vectors.addProperty("ADBE Vector Graphic - Fill");
            fill.property("ADBE Vector Fill Color").setValue(bg.color);
            fill.property("ADBE Vector Fill Opacity").setValue(bg.opacity * 100);
            vectors.property("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").expression =
                colorExpression(bg.color, item.name + " Plate");
            var path = vectors.property("ADBE Vector Shape - Rect");
            var follow = [
                "var t = " + layerRef(item.name) + ";",
                "var r = t.sourceRectAtTime(time, false);",
                bg.followText
                    ? "var x = r.left - " + (bg.padLeft + gapLeft) + ", w = r.width > 0 ? r.width + " +
                        (bg.padLeft + bg.padRight + gapWidth) + " : 0;"
                    : "var x = " + (bg.left - offX) + ", w = " + bg.width + ";"
            ].join("\n");
            path.property("ADBE Vector Rect Size").expression =
                follow + "\n[w, w > 0 ? " + bg.height + " : 0];";
            path.property("ADBE Vector Rect Position").expression =
                follow + "\n[x + w / 2, " + (bg.top - offY + bg.height / 2) + "];";
            if (bg.radius > 0) {
                path.property("ADBE Vector Rect Roundness").setValue(Math.min(bg.radius, bg.height / 2));
            }
            plate.setParentWithJump(layer);
            transformOf(plate).property("ADBE Position").setValue([0, 0]);
            if (text.fitWidth > 0) {
                /* The text is squeezed; its plate keeps the box size. */
                transformOf(plate).property("ADBE Scale").expression = [
                    "var t = " + layerRef(item.name) + ";",
                    "var r = t.sourceRectAtTime(time, false);",
                    squeeze,
                    "[value[0] / k, value[1]];"
                ].join("\n");
            } else if (text.rise > 0 && !bg.followText) {
                /* A fixed plate stays put while edited text realigns. */
                transformOf(plate).property("ADBE Position").expression =
                    "var a = " + layerRef(item.name) + ".transform.anchorPoint;\n" +
                    "[a[0] - " + (-offX) + ", a[1] - " + (-offY) + "];";
            }
            transformOf(plate).property("ADBE Anchor Point").setValue([0, 0]);
            transformOf(plate).property("ADBE Scale").setValue([100, 100]);
            transformOf(plate).property("ADBE Rotate Z").setValue(0);
            transformOf(plate).property("ADBE Opacity").expression =
                "value * " + layerRef(item.name) + ".transform.opacity / 100";
            addWipes(plate, item, "var t = " + layerRef(item.name) + ";\n" +
                bounds.replace("sourceRectAtTime", "t.sourceRectAtTime"));
            addBlur(plate, item);
            plate.moveAfter(layer);
        }
        return { layer: layer, plate: plate };
    }

    /* ── Media ───────────────────────────────────────────────────── */

    var footage = {};

    function buildMedia(comp, item) {
        var media = item.media;
        if (!footage[media.path]) {
            footage[media.path] = app.project.importFile(new ImportOptions(new File(media.path)));
        }
        var source = footage[media.path];
        var layer = comp.layers.add(source);
        layer.name = item.name;
        if (item.kind !== "image") {
            layer.startTime = item["in"] - media.inPoint;
        }
        setTiming(layer, item);
        if (item.kind === "audio") {
            return layer;
        }
        var sx = media.width / source.width, sy = media.height / source.height;
        if (media.fit !== "stretch") {
            sx = sy = Math.min(sx, sy);
        }
        item.fitScale = [sx * 100, sy * 100];
        applyTransform(layer, item, sx, sy);
        var cx = (0.5 - media.originX) * media.width, cy = (0.5 - media.originY) * media.height;
        transformOf(layer).property("ADBE Anchor Point").setValue(
            [source.width / 2 - cx / sx, source.height / 2 - cy / sy]);
        addWipes(layer, item, "var b = [0, 0, width, height];");
        addBlur(layer, item);
        addShadow(layer, item);
        return layer;
    }

    /* ── Motion blur ─────────────────────────────────────────────── */

    /* A group's motion blur covers its members. */
    function motionBlurOf(item, nodes) {
        var seen = 0, node;
        while (item && seen++ < 64) {
            if (item.motionBlur) {
                return item.motionBlur;
            }
            node = item.opacityParent ? nodes[item.opacityParent] : null;
            item = node ? node.item : null;
        }
        return null;
    }

    /* After Effects has one shutter per composition: the widest one wins. */
    function applyMotionBlur(comp, nodes) {
        var widest = null, samples = 2, differing = false, i, blur, node;
        for (i = 0; i < S.layers.length; i++) {
            blur = motionBlurOf(S.layers[i], nodes);
            if (!blur || S.layers[i].kind === "audio" || S.layers[i].kind === "null") {
                continue;
            }
            node = nodes[S.layers[i].id];
            node.layer.motionBlur = true;
            if (node.plate) {
                node.plate.motionBlur = true;
            }
            differing = differing || (widest !== null &&
                (widest.angle !== blur.angle || widest.centered !== blur.centered));
            if (!widest || blur.angle > widest.angle) {
                widest = blur;
            }
            samples = Math.max(samples, blur.samples);
        }
        if (!widest) {
            return;
        }
        comp.motionBlur = true;
        comp.shutterAngle = Math.round(widest.angle);
        comp.shutterPhase = widest.centered ? -Math.round(widest.angle / 2) : 0;
        comp.motionBlurAdaptiveSampleLimit = Math.max(128, samples);
        comp.motionBlurSamplesPerFrame = Math.max(16, samples);
        if (differing) {
            notes.push("Motion blur layers use one shared shutter angle in After Effects.");
        }
    }

    /* ── Composition ─────────────────────────────────────────────── */

    function publish(property, comp, name) {
        try {
            if (property.canAddToMotionGraphicsTemplate(comp)) {
                property.addToMotionGraphicsTemplateAs(comp, name);
                return;
            }
        } catch (e) {}
        notes.push("Could not publish \"" + name + "\" to Essential Graphics.");
    }

    function protect(comp, name, start, length) {
        if (length <= 0) {
            return;
        }
        var marker = new MarkerValue(name);
        marker.duration = length;
        marker.protectedRegion = true;
        comp.markerProperty.setValueAtTime(start, marker);
    }

    function build() {
        var comp = app.project.items.addComp(S.name, S.width, S.height, 1, S.duration, S.fps);
        controls = newNull(comp, CONTROLS);
        controls.enabled = false;

        var nodes = {}, i, item, node;
        for (i = 0; i < S.layers.length; i++) {
            item = S.layers[i];
            node = { item: item, layer: null, carrier: null, plate: null };
            try {
                if (item.kind === "null") {
                    node.layer = newNull(comp, item.name);
                    setTiming(node.layer, item);
                    applyTransform(node.layer, item);
                } else if (item.kind === "text") {
                    var built = buildText(comp, item);
                    node.layer = built.layer;
                    node.plate = built.plate;
                } else if (item.kind === "shape") {
                    node.layer = buildShape(comp, item);
                } else {
                    node.layer = buildMedia(comp, item);
                }
            } catch (e) {
                throw new Error("Layer \"" + item.name + "\": " + e.message + " (builder line " + e.line + ")");
            }
            if (item.kind !== "audio") {
                applyTrack(transformOf(node.layer).property("ADBE Opacity"), item.transform.opacity);
            }
            if (item.blend && BlendingMode[item.blend]) {
                node.layer.blendingMode = BlendingMode[item.blend];
            }
            if (item.isParent && item.kind !== "null") {
                /* Transform parenting goes through a control null so that the
                 * children do not inherit the parent's anchor or text fit. */
                node.carrier = newNull(comp, item.name + " Control");
                applyTransform(node.carrier, item);
                var own = transformOf(node.layer);
                own.property("ADBE Position").dimensionsSeparated = false;
                node.layer.setParentWithJump(node.carrier);
                var j;
                var position = transformOf(node.layer).property("ADBE Position");
                while (position.numKeys > 0) {
                    position.removeKey(1);
                }
                position.setValue([0, 0]);
                var fixed = ["ADBE Scale", "ADBE Rotate Z"];
                for (j = 0; j < fixed.length; j++) {
                    var property = transformOf(node.layer).property(fixed[j]);
                    while (property.numKeys > 0) {
                        property.removeKey(1);
                    }
                    property.setValue(fixed[j] === "ADBE Scale" ? item.fitScale || [100, 100] : 0);
                }
            }
            nodes[item.id] = node;
        }

        for (i = 0; i < S.layers.length; i++) {
            item = S.layers[i];
            node = nodes[item.id];
            var child = node.carrier || node.layer;
            if (item.parent && nodes[item.parent]) {
                var parent = nodes[item.parent].carrier || nodes[item.parent].layer;
                child.setParentWithJump(parent);
            }
            if (item.opacityParent && nodes[item.opacityParent] && item.kind !== "audio") {
                transformOf(node.layer).property("ADBE Opacity").expression =
                    "value * " + layerRef(nodes[item.opacityParent].item.name) + ".transform.opacity / 100";
            }
            if (!item.visible) {
                node.layer.enabled = false;
                if (node.plate) {
                    node.plate.enabled = false;
                }
            }
        }

        /* Before the mattes, so that duplicated matte layers inherit it. */
        applyMotionBlur(comp, nodes);

        for (i = 0; i < S.layers.length; i++) {
            item = S.layers[i];
            if (!item.matte || !nodes[item.matteSource]) {
                continue;
            }
            node = nodes[item.id];
            var matte = nodes[item.matteSource].layer;
            if (item.matteSourceVisible) {
                var copy = matte.duplicate();
                copy.name = matte.name + " Visible";
                copy.enabled = true;
                copy.moveAfter(matte);
            }
            node.layer.setTrackMatte(matte, TrackMatteType[item.matte]);
            if (node.plate) {
                node.plate.setTrackMatte(matte, TrackMatteType[item.matte]);
            }
        }

        controls.moveToBeginning();
        comp.motionGraphicsTemplateName = S.name;

        /* Essential Graphics lists the newest property first, so the colours
         * are published before the texts, last colour first. */
        for (i = controlOrder.length - 1; i >= 0; i--) {
            publish(controls.property("ADBE Effect Parade").property(controlOrder[i]).property(1),
                comp, controlOrder[i]);
        }
        var anyExposed = false;
        for (i = 0; i < S.layers.length; i++) {
            if (S.layers[i].kind === "text" && S.layers[i].text.expose) {
                anyExposed = true;
            }
        }
        for (i = S.layers.length - 1; i >= 0; i--) {
            item = S.layers[i];
            if (item.kind === "text" && (item.text.expose || !anyExposed)) {
                publish(nodes[item.id].layer.property("ADBE Text Properties").property("ADBE Text Document"),
                    comp, item.name);
            }
        }

        protect(comp, "Intro", 0, S.intro);
        protect(comp, "Outro", S.duration - S.outro, S.outro);
        comp.time = Math.min(S.posterTime, S.duration - 1 / S.fps);
        comp.openInViewer();

        app.project.save(new File(S.projectPath));
        if (!comp.exportAsMotionGraphicsTemplate(true, S.outputFolder)) {
            throw new Error("After Effects did not export the Motion Graphics Template.");
        }
        app.project.save(new File(S.projectPath));
    }

    if (!canWriteFiles()) {
        alert("Flux Motion export needs Edit > Preferences > Scripting & Expressions > " +
            "\"Allow Scripts to Write Files and Access Network\". Enable it and run the export again.");
        return;
    }
    /* Replace an open project before dialogs are suppressed, so that After
     * Effects still asks about unsaved work. */
    if (!app.project || app.project.numItems > 0) {
        if (!app.newProject()) {
            writeResult(["ERROR", "Export cancelled: the open After Effects project was kept."]);
            return;
        }
    }
    app.beginSuppressDialogs();
    try {
        build();
        writeResult(["OK", S.mogrtPath].concat(notes));
    } catch (error) {
        writeResult(["ERROR", error.toString()].concat(notes));
    }
    app.endSuppressDialogs(false);
})(FXM_SCENE);
