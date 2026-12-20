# Lookup inspector

Open the font in VisualMetaFont, choose **Layout**, select the Mushaf layout, and double-click a lookup in the **Features** tree.

## Review a word

**Text examples** shapes each complete Arabic line at natural width with its original characters and CGJs. Select **Find on page**, **Scan all pages**, **Inspect text**, or **Open text…** for a UTF-8 corpus. **Show full line** includes the surrounding words. **Save example** keeps the original line and word address in the editor’s settings for this font, layout, and lookup. **Saved examples** shapes them again with the current font.

With **qpc_v4_layout**, the inspector finds the 1441 manuscript catalog in the workspace. **Manuscript catalog…** lets you choose its location. For a word with matching text and address, the font is on the left and the original outlines are on the right at 66 FU per PDF point. Teal identifies the selected mark in the drawing when the catalog assigns its contour unambiguously.

Try `joinedsmallletters` on **page 17, line 3, word 4** for the small alef before waw, or **page 15, line 12, word 2** for the small alef before medial heh. The inspector shows the distance from the mark to its carrier and to the following base. The horizontal guide measures the nearest ink on each side at the selected height. An open side means that no ink bounds it in the displayed sample at that height.

## Adjust an attachment

1. Select the attachment. **Open owning lookup** follows a contextual rule to the lookup that supplies the anchor and carries the same word along. **Related lookups** lists its compiled callers and children.
2. Choose **The attachment on this base** to edit the base offset shared by its mark class, or **The anchor on this mark** to edit that mark across bases in the same class. **Show shared anchor** filters the scanned words to that exact adjustment.
3. Drag the teal ink or use the arrows. Both move the ink in the indicated direction. Each arrow moves 1 FU, or 10 FU with Shift. **Previous mark** overlays the position before the most recent edit on this example.
4. Use **Undo** and **Redo** to compare other words sharing the adjustment. **Save adjustments** writes the layout edits to the project’s `parameters.json`. **Save example** saves only review text.

Closing only the inspector keeps unsaved adjustments in the Layout window. Closing the Layout window without saving discards them.

Use the left and right width controls to vary one shaped instance within its font limits. Text examples start with any extension already introduced by the joining context. **Glyphs and rule details** shows the actual axes, positions, advances, and source clusters. Double-click a glyph there to open its design.

## Interpret coverage

**Rule combinations** enumerates the inputs and surrounding glyphs declared by compiled positioning rules. **Attachment coverage…** counts words, distinct bases, and distinct marks observed for each final attachment class in the scanned text. A class without an example is a candidate for an additional attested word. Shared classes may serve several contextual rules.

For broader Arabic coverage, keep linguistically verified texts as regression examples. A scan measures shaping behavior on the supplied corpus. Full-page justification and comparison across OpenType engines use the workspace’s font validation tools.

For a GSUB action called only inside another lookup, follow **Related lookups → Called by** to inspect its effect in a word. The release shaper exposes the enclosing substitution pass and the final mark attachments.
