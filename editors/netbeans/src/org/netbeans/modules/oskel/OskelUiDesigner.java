package org.netbeans.modules.oskel;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.List;

/**
 * Runs a design through the compiler: writes the program the tree builds, runs
 * it with {@code --dump} and answers the layout it printed.
 *
 * <p>The designer paints the program's own display list rather than a layout it
 * computes, so the canvas cannot disagree with the file "Export to Oskel"
 * writes -- both come from {@link OskelUiDesign#toOskel}.
 */
public final class OskelUiDesigner {

    /** The file the design is rendered through; one per design directory. */
    private static final String PROGRAM = "design.oskl";

    private OskelUiDesigner() {
    }

    /**
     * Renders {@code root} through {@code compiler}, writing the program into
     * {@code dir}.
     *
     * @throws IOException when the program fails to build or prints no dump;
     *     the message is the compiler's first line
     */
    public static OskelUiPreview render(OskelUiDesign.Widget root, int width, int height,
            File compiler, File dir) throws IOException {
        File program = new File(dir, PROGRAM);
        export(root, width, height, program);
        OskelRunner.Result result = OskelRunner.run(compiler, program,
                Collections.singletonList("--dump"));
        if (result.getExitCode() != 0) {
            throw new IOException(firstLine(result.getOutput()));
        }
        try {
            return OskelUiPreview.parse(result.getOutput());
        } catch (IllegalArgumentException ex) {
            throw new IOException(ex.getMessage());
        }
    }

    /** Writes the program that builds {@code root}. */
    public static void export(OskelUiDesign.Widget root, int width, int height, File target)
            throws IOException {
        Files.write(target.toPath(),
                OskelUiDesign.toOskel(root, width, height).getBytes(StandardCharsets.UTF_8));
    }

    /**
     * A free name beside {@code folder} for the export: {@code <base>-ui.oskl},
     * then {@code <base>-ui-2.oskl} and so on, so an export never overwrites a
     * file the user edited.
     */
    public static File freeTarget(File folder, String base) {
        String stem = base.isEmpty() ? "ui" : base + "-ui";
        File target = new File(folder, stem + ".oskl");
        for (int n = 2; target.exists(); n++) {
            target = new File(folder, stem + "-" + n + ".oskl");
        }
        return target;
    }

    private static String firstLine(String output) {
        int newline = output.indexOf('\n');
        String line = newline < 0 ? output : output.substring(0, newline);
        return line.trim().isEmpty() ? "the program printed no dump" : line.trim();
    }

    /** The dumped node at the same place as {@code widget}, or {@code null}. */
    public static OskelUiPreview.Node nodeFor(OskelUiDesign.Widget root,
            OskelUiDesign.Widget widget, OskelUiPreview preview) {
        if (preview == null) {
            return null;
        }
        return nodeFor(root, widget, preview.getTree());
    }

    private static OskelUiPreview.Node nodeFor(OskelUiDesign.Widget model,
            OskelUiDesign.Widget target, OskelUiPreview.Node dumped) {
        if (model == target) {
            return dumped;
        }
        List<OskelUiPreview.Node> kids = dumpedChildren(dumped, model);
        for (int i = 0; i < model.getChildren().size() && i < kids.size(); i++) {
            OskelUiPreview.Node found = nodeFor(model.getChildren().get(i), target, kids.get(i));
            if (found != null) {
                return found;
            }
        }
        return null;
    }

    /** The design widget a dumped node belongs to, or {@code null}. */
    public static OskelUiDesign.Widget widgetFor(OskelUiDesign.Widget root,
            OskelUiPreview preview, OskelUiPreview.Node node) {
        if (preview == null || node == null) {
            return null;
        }
        return widgetFor(root, preview.getTree(), node);
    }

    private static OskelUiDesign.Widget widgetFor(OskelUiDesign.Widget model,
            OskelUiPreview.Node dumped, OskelUiPreview.Node target) {
        if (dumped == target) {
            return model;
        }
        // A card's own column is not part of the model; the click belongs to the
        // card, not to a widget the designer cannot select.
        if ("Card".equals(model.getKind()) && !dumped.getChildren().isEmpty()
                && dumped.getChildren().get(0) == target) {
            return model;
        }
        List<OskelUiPreview.Node> kids = dumpedChildren(dumped, model);
        for (int i = 0; i < kids.size(); i++) {
            if (i >= model.getChildren().size()) {
                // A widget with internal children the model does not show (an
                // empty state) answers itself for a click inside it.
                if (contains(kids.get(i), target)) {
                    return model;
                }
                continue;
            }
            OskelUiDesign.Widget found = widgetFor(model.getChildren().get(i), kids.get(i), target);
            if (found != null) {
                return found;
            }
        }
        return null;
    }

    /**
     * The dumped children that correspond to {@code model}'s children. A card
     * wraps its content in a column of its own, so its child is one level deeper
     * than the model's.
     */
    private static List<OskelUiPreview.Node> dumpedChildren(OskelUiPreview.Node dumped,
            OskelUiDesign.Widget model) {
        if (dumped == null) {
            return List.of();
        }
        if (model != null && "Card".equals(model.getKind())) {
            if (dumped.getChildren().isEmpty()) {
                return List.of();
            }
            return dumped.getChildren().get(0).getChildren();
        }
        return dumped.getChildren();
    }

    private static boolean contains(OskelUiPreview.Node node, OskelUiPreview.Node target) {
        if (node == target) {
            return true;
        }
        for (OskelUiPreview.Node child : node.getChildren()) {
            if (contains(child, target)) {
                return true;
            }
        }
        return false;
    }

    /** The child indices from the root to {@code widget}, or {@code null}. */
    public static List<Integer> pathOf(OskelUiDesign.Widget root, OskelUiDesign.Widget widget) {
        java.util.ArrayList<Integer> path = new java.util.ArrayList<>();
        return walk(root, widget, path) ? path : null;
    }

    private static boolean walk(OskelUiDesign.Widget node, OskelUiDesign.Widget target,
            java.util.ArrayList<Integer> path) {
        if (node == target) {
            return true;
        }
        List<OskelUiDesign.Widget> children = node.getChildren();
        for (int i = 0; i < children.size(); i++) {
            path.add(i);
            if (walk(children.get(i), target, path)) {
                return true;
            }
            path.remove(path.size() - 1);
        }
        return false;
    }
}
