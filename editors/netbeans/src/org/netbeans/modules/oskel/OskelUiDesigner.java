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
        List<Integer> path = pathOf(root, widget);
        if (path == null || preview == null) {
            return null;
        }
        OskelUiPreview.Node node = preview.getTree();
        for (int index : path) {
            if (node == null || index >= node.getChildren().size()) {
                return null;
            }
            node = node.getChildren().get(index);
        }
        return node;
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
