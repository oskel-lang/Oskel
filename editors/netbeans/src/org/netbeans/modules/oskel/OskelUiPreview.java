package org.netbeans.modules.oskel;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;

/**
 * A laid-out UI tree as {@code oskel <file> --dump} writes it: the viewport,
 * the background and the display list.
 *
 * <p>The display list is the renderer's own output, not a guess made by the
 * IDE: {@code std.ui.commands} is what the Skia and SDL backends paint, so the
 * preview shows the same rectangles and text the program would.
 */
public final class OskelUiPreview {

    /** One paint command, with the fields every kind carries. */
    public static final class Command {

        private final String kind;
        private final int x;
        private final int y;
        private final int w;
        private final int h;
        private final int color;
        private final int size;
        private final int radius;
        private final String text;
        private final String family;
        private final String fontFile;

        Command(String kind, int x, int y, int w, int h, int color, int size,
                int radius, String text, String family, String fontFile) {
            this.kind = kind;
            this.x = x;
            this.y = y;
            this.w = w;
            this.h = h;
            this.color = color;
            this.size = size;
            this.radius = radius;
            this.text = text;
            this.family = family;
            this.fontFile = fontFile;
        }

        public String getKind() {
            return kind;
        }

        public int getX() {
            return x;
        }

        public int getY() {
            return y;
        }

        public int getW() {
            return w;
        }

        public int getH() {
            return h;
        }

        public int getColor() {
            return color;
        }

        public int getSize() {
            return size;
        }

        public int getRadius() {
            return radius;
        }

        public String getText() {
            return text;
        }

        public String getFamily() {
            return family;
        }

        public String getFontFile() {
            return fontFile;
        }
    }


    /** One node of the widget tree: its kind, its frame and its children. */
    public static final class Node {

        private final String kind;
        private final int x;
        private final int y;
        private final int w;
        private final int h;
        private final List<Node> children;

        Node(String kind, int x, int y, int w, int h, List<Node> children) {
            this.kind = kind;
            this.x = x;
            this.y = y;
            this.w = w;
            this.h = h;
            this.children = Collections.unmodifiableList(children);
        }

        public String getKind() {
            return kind;
        }

        public int getX() {
            return x;
        }

        public int getY() {
            return y;
        }

        public int getW() {
            return w;
        }

        public int getH() {
            return h;
        }

        public List<Node> getChildren() {
            return children;
        }

        /** A one-line label, as a tree row shows it. */
        @Override
        public String toString() {
            return kind + "  " + w + " x " + h;
        }
    }
    private final int width;
    private final int height;
    private final int background;
    private final List<Command> commands;
    private final Node tree;

    private OskelUiPreview(int width, int height, int background, List<Command> commands,
            Node tree) {
        this.width = width;
        this.height = height;
        this.background = background;
        this.commands = Collections.unmodifiableList(commands);
        this.tree = tree;
    }

    public int getWidth() {
        return width;
    }

    public int getHeight() {
        return height;
    }

    public int getBackground() {
        return background;
    }

    public List<Command> getCommands() {
        return commands;
    }

    /**
     * The deepest node whose frame contains the point, or {@code null} when the
     * point is outside the tree.
     *
     * <p>The children are walked last to first because the display list paints
     * them in that order: a later sibling covers an earlier one, so the point
     * belongs to whichever of them was painted on top.
     */
    public static Node hitTest(Node root, int x, int y) {
        if (root == null || !contains(root, x, y)) {
            return null;
        }
        List<Node> children = root.getChildren();
        for (int i = children.size() - 1; i >= 0; i--) {
            Node hit = hitTest(children.get(i), x, y);
            if (hit != null) {
                return hit;
            }
        }
        return root;
    }

    private static boolean contains(Node node, int x, int y) {
        return x >= node.getX() && x < node.getX() + node.getW()
                && y >= node.getY() && y < node.getY() + node.getH();
    }

    /**
     * The commands that paint a node: the ones drawn over exactly its frame,
     * plus -- for a leaf -- the text that starts inside it, because a button's
     * label is inset in the box it fills.
     */
    public List<Command> paintOf(Node node) {
        List<Command> out = new ArrayList<>();
        boolean leaf = node.getChildren().isEmpty();
        for (Command command : commands) {
            boolean sameFrame = command.getX() == node.getX() && command.getY() == node.getY()
                    && command.getW() == node.getW() && command.getH() == node.getH();
            // A text command's box is the line's advance, not the widget's
            // frame, and a label is inset in the box it sits on, so a leaf
            // owns the text that starts inside it.
            boolean innerText = leaf && "text".equals(command.getKind())
                    && command.getText() != null
                    && contains(node, command.getX(), command.getY());
            if (sameFrame || innerText) {
                out.add(command);
            }
        }
        return out;
    }

    /** A plain-text property sheet for one node, as the inspector shows it. */
    public String inspectorFor(Node node) {
        StringBuilder out = new StringBuilder();
        out.append(node.getKind()).append('\n');
        out.append("frame  ").append(node.getX()).append(", ").append(node.getY())
                .append("  ").append(node.getW()).append(" x ").append(node.getH()).append('\n');
        if (!node.getChildren().isEmpty()) {
            out.append("children  ").append(node.getChildren().size()).append('\n');
        }
        List<Command> paint = paintOf(node);
        if (!paint.isEmpty()) {
            out.append("\npaint\n");
            for (Command command : paint) {
                out.append("  ").append(command.getKind()).append(' ')
                        .append(command.getX()).append(',').append(command.getY())
                        .append(' ').append(command.getW()).append('x').append(command.getH());
                if (command.getText() != null) {
                    out.append("  \"").append(command.getText()).append('"');
                }
                if (command.getSize() > 0) {
                    out.append("  ").append(command.getSize()).append("px");
                }
                out.append("  #").append(String.format("%06X", command.getColor() & 0xFFFFFF))
                        .append('\n');
            }
        }
        return out.toString();
    }

    /** The widget tree, or {@code null} when the program printed no `tree`. */
    public Node getTree() {
        return tree;
    }

    /**
     * The dump inside a run's output. A host without the JIT prints an
     * advisory before the program starts, and the runner merges stderr into
     * the same stream, so the object the program printed is not necessarily
     * the first thing in the text. The dump is one line, so the answer starts
     * at the first line that opens it.
     */
    private static String dumpOf(String output) {
        int at = 0;
        while (at < output.length()) {
            int end = output.indexOf('\n', at);
            String line = (end < 0 ? output.substring(at) : output.substring(at, end)).trim();
            if (!line.isEmpty() && line.charAt(0) == '{') {
                return output.substring(at).trim();
            }
            if (end < 0) {
                break;
            }
            at = end + 1;
        }
        return output;
    }

    /** Reads the dump, rejecting a document that is not one. */
    public static OskelUiPreview parse(String output) {
        Object document = OskelJson.parse(dumpOf(output));
        if (!(document instanceof Map)) {
            throw new IllegalArgumentException("the dump is not a JSON object");
        }
        Map<?, ?> root = (Map<?, ?>) document;
        int width = number(root.get("width"));
        int height = number(root.get("height"));
        int background = number(root.get("background"));
        Object list = root.get("commands");
        if (!(list instanceof List)) {
            throw new IllegalArgumentException("the dump has no 'commands' array");
        }
        List<Command> commands = new ArrayList<>();
        for (Object item : (List<?>) list) {
            if (!(item instanceof Map)) {
                continue;
            }
            Map<?, ?> entry = (Map<?, ?>) item;
            commands.add(new Command(
                    string(entry.get("kind")),
                    number(entry.get("x")),
                    number(entry.get("y")),
                    number(entry.get("w")),
                    number(entry.get("h")),
                    number(entry.get("color")),
                    number(entry.get("size")),
                    number(entry.get("radius")),
                    string(entry.get("text")),
                    string(entry.get("family")),
                    string(entry.get("fontFile"))));
        }
        Object tree = root.get("tree");
        return new OskelUiPreview(width, height, background, commands,
                tree instanceof Map ? node((Map<?, ?>) tree) : null);
    }

    private static Node node(Map<?, ?> entry) {
        List<Node> children = new ArrayList<>();
        Object list = entry.get("children");
        if (list instanceof List) {
            for (Object item : (List<?>) list) {
                if (item instanceof Map) {
                    children.add(node((Map<?, ?>) item));
                }
            }
        }
        return new Node(string(entry.get("kind")), number(entry.get("x")), number(entry.get("y")),
                number(entry.get("w")), number(entry.get("h")), children);
    }

    private static int number(Object value) {
        if (value instanceof Long) {
            return (int) (long) (Long) value;
        }
        if (value instanceof Double) {
            return (int) (double) (Double) value;
        }
        return 0;
    }

    private static String string(Object value) {
        return value instanceof String ? (String) value : "";
    }
}
