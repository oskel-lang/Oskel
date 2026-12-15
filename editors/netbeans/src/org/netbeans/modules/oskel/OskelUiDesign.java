package org.netbeans.modules.oskel;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The widget tree a designer edits, and the Oskel program that reproduces it.
 *
 * <p>The designer does not re-implement {@code std.ui}: it keeps a tree of
 * kinds, writes the program that builds that tree, and paints the
 * {@code --dump} the program prints. Adding a widget therefore costs one
 * compile-and-run, and the canvas can never disagree with the code the export
 * writes.
 */
public final class OskelUiDesign {

    /** One widget: its kind, the label a leaf shows and its children. */
    public static final class Widget {

        private final String kind;
        private String text;
        private boolean checked;
        private int value = 50;
        private final List<Widget> children = new ArrayList<>();

        Widget(String kind, String text) {
            this.kind = kind;
            this.text = text;
        }

        public String getKind() {
            return kind;
        }

        public String getText() {
            return text;
        }

        public void setText(String text) {
            this.text = text;
        }

        public boolean isChecked() {
            return checked;
        }

        public void setChecked(boolean checked) {
            this.checked = checked;
        }

        public int getValue() {
            return value;
        }

        public void setValue(int value) {
            this.value = value;
        }

        public List<Widget> getChildren() {
            return children;
        }

        @Override
        public String toString() {
            return children.isEmpty() ? kind : kind + " (" + children.size() + ")";
        }
    }

    /** The palette, in the order it offers the widgets. */
    private static final List<String> KINDS = Arrays.asList(
            "Text", "Button", "Checkbox", "TextField", "Switch", "Slider",
            "ProgressBar", "Link", "Badge", "Avatar", "Divider", "Spinner",
            "Chip", "Alert", "Skeleton", "EmptyState", "Spacer",
            "Column", "Row", "Card", "Panel");

    /** The kinds that hold children; a leaf added to one is rejected. */
    private static final List<String> CONTAINERS = Arrays.asList(
            "Column", "Row", "Card", "Panel");

    /** The containers that take exactly one child. */
    private static final List<String> SINGLE_CHILD = Arrays.asList("Card", "Panel");

    /** The kinds whose label the designer's field can edit. */
    private static final List<String> TEXT_KINDS = Arrays.asList(
            "Text", "Button", "Checkbox", "TextField", "Switch", "Link", "Badge",
            "Avatar", "Chip", "Alert", "EmptyState", "Card");

    /** The kinds a canvas click toggles. */
    private static final List<String> STATE_KINDS = Arrays.asList("Checkbox", "Switch", "Chip");

    /** The kinds a canvas click sets from its position. */
    private static final List<String> VALUE_KINDS = Arrays.asList("Slider");

    private OskelUiDesign() {
    }

    public static List<String> kinds() {
        return KINDS;
    }

    public static boolean acceptsChildren(String kind) {
        return CONTAINERS.contains(kind);
    }

    /** Whether {@code kind} shows a text label the designer can edit. */
    public static boolean hasText(String kind) {
        return TEXT_KINDS.contains(kind);
    }

    /** The most children {@code kind} holds; a single-child container takes one. */
    public static int maxChildren(String kind) {
        return SINGLE_CHILD.contains(kind) ? 1 : Integer.MAX_VALUE;
    }

    /** Whether {@code kind} carries an on/off state a canvas click toggles. */
    public static boolean hasState(String kind) {
        return STATE_KINDS.contains(kind);
    }

    /** Whether {@code kind} carries an integer value a canvas click sets. */
    public static boolean hasValue(String kind) {
        return VALUE_KINDS.contains(kind);
    }

    /** A new design: a column with a label and a button, so the canvas has content. */
    public static Widget root() {
        Widget column = new Widget("Column", null);
        column.getChildren().add(new Widget("Text", "Text"));
        column.getChildren().add(new Widget("Button", "Button"));
        return column;
    }

    /**
     * Appends a widget of {@code kind} to {@code parent}. A single-child
     * container takes the new widget in place of its child; a new one starts
     * with a text child so the canvas and the exported program show one tree.
     */
    public static Widget add(Widget parent, String kind) {
        if (!acceptsChildren(parent.getKind())) {
            throw new IllegalArgumentException(parent.getKind() + " holds no children");
        }
        if (!KINDS.contains(kind)) {
            throw new IllegalArgumentException("unknown widget '" + kind + "'");
        }
        Widget child = new Widget(kind, defaultText(kind));
        if (SINGLE_CHILD.contains(kind)) {
            child.getChildren().add(new Widget("Text", "Text"));
        }
        if (parent.getChildren().size() >= maxChildren(parent.getKind())) {
            parent.getChildren().set(0, child);
        } else {
            parent.getChildren().add(child);
        }
        return child;
    }

    private static String defaultText(String kind) {
        switch (kind) {
            case "Text":
                return "Text";
            case "Button":
                return "Button";
            case "Checkbox":
                return "Checkbox";
            case "TextField":
                return "Placeholder";
            case "Switch":
                return "Switch";
            case "Link":
                return "Link";
            case "Badge":
                return "Badge";
            case "Avatar":
                return "Avatar";
            case "Chip":
                return "Chip";
            case "Alert":
                return "Something happened";
            case "EmptyState":
                return "Nothing here";
            case "Card":
                return "Card";
            default:
                return null;
        }
    }

    /** The parent of {@code widget}, or {@code null} for the root and for a stranger. */
    public static Widget parentOf(Widget root, Widget widget) {
        for (Widget child : root.getChildren()) {
            if (child == widget) {
                return root;
            }
            Widget found = parentOf(child, widget);
            if (found != null) {
                return found;
            }
        }
        return null;
    }

    /** Removes {@code widget} from the design; the root itself cannot be removed. */
    public static boolean remove(Widget root, Widget widget) {
        Widget parent = parentOf(root, widget);
        if (parent == null || SINGLE_CHILD.contains(parent.getKind())) {
            return false;
        }
        parent.getChildren().remove(widget);
        return true;
    }

    /** Moves {@code widget} one place towards the start (-1) or the end (+1). */
    public static boolean move(Widget root, Widget widget, int delta) {
        Widget parent = parentOf(root, widget);
        if (parent == null) {
            return false;
        }
        List<Widget> siblings = parent.getChildren();
        int from = siblings.indexOf(widget);
        int to = from + delta;
        if (to < 0 || to >= siblings.size()) {
            return false;
        }
        siblings.remove(from);
        siblings.add(to, widget);
        return true;
    }

    /** Flips the on/off state of a toggle widget. */
    public static boolean toggle(Widget widget) {
        if (widget == null || !hasState(widget.getKind())) {
            return false;
        }
        widget.setChecked(!widget.isChecked());
        return true;
    }

    /** Sets a slider's value, clamped to 0..100; false when it did not move. */
    public static boolean setValue(Widget widget, int value) {
        if (widget == null || !hasValue(widget.getKind())) {
            return false;
        }
        int next = Math.max(0, Math.min(100, value));
        if (next == widget.getValue()) {
            return false;
        }
        widget.setValue(next);
        return true;
    }

    /**
     * Applies a canvas click to a stateful widget: a toggle flips and a slider
     * takes the position of {@code x} in its frame. True when the design changed.
     */
    public static boolean interact(Widget widget, int frameX, int frameW, int x) {
        if (widget == null) {
            return false;
        }
        if (hasState(widget.getKind())) {
            return toggle(widget);
        }
        if (hasValue(widget.getKind()) && frameW > 0) {
            int next = (int) Math.round((x - frameX) * 100.0 / frameW);
            return setValue(widget, next);
        }
        return false;
    }

    /**
     * Inserts a deep copy of {@code widget} right after it. The root and a child
     * of a single-child container have no room for a sibling, so they answer
     * {@code null}.
     */
    public static Widget duplicate(Widget root, Widget widget) {
        Widget parent = parentOf(root, widget);
        if (parent == null || parent.getChildren().size() >= maxChildren(parent.getKind())) {
            return null;
        }
        Widget copy = clone(widget);
        parent.getChildren().add(parent.getChildren().indexOf(widget) + 1, copy);
        return copy;
    }

    private static Widget clone(Widget widget) {
        Widget copy = new Widget(widget.getKind(), widget.getText());
        copy.setChecked(widget.isChecked());
        copy.setValue(widget.getValue());
        for (Widget child : widget.getChildren()) {
            copy.getChildren().add(clone(child));
        }
        return copy;
    }

    /**
     * The program that builds {@code root} and prints the same {@code --dump} a
     * hand-written example does, so the designer can paint what it generated.
     */
    public static String toOskel(Widget root, int width, int height) {
        Map<Widget, String> names = stateNames(root);
        StringBuilder out = new StringBuilder();
        out.append("// Generated by the Oskel UI designer. Edit it like any program.\n");
        out.append("import std.json as json;\n");
        out.append("import std.ui as ui;\n\n");
        out.append("const WIDTH = ").append(width).append(";\n");
        out.append("const HEIGHT = ").append(height).append(";\n\n");
        out.append("let theme = ui.darkTheme();\n");
        out.append("var root = nil;\n");
        for (Map.Entry<Widget, String> entry : names.entrySet()) {
            Widget node = entry.getKey();
            out.append("let ").append(entry.getValue()).append(" = ui.signal(");
            out.append(hasState(node.getKind())
                    ? (node.isChecked() ? "true" : "false")
                    : Integer.toString(node.getValue()));
            out.append(");\n");
        }
        out.append("\nfn content(): any {\n");
        out.append("  return ").append(expression(root, "  ", names)).append(";\n");
        out.append("}\n\n");
        out.append("root = content();\n");
        if (!names.isEmpty()) {
            out.append("_ = ui.effect(() => {\n");
            out.append("  root.children = content().children;\n");
            out.append("  ui.layout(root, WIDTH, HEIGHT);\n");
            out.append("});\n\n");
        } else {
            out.append("ui.layout(root, WIDTH, HEIGHT);\n\n");
        }
        out.append("let argv = args();\n");
        out.append("if (len(argv) > 0 && argv[0] == \"--dump\") {\n");
        out.append("  print(json.stringify({\n");
        out.append("    \"width\": WIDTH,\n");
        out.append("    \"height\": HEIGHT,\n");
        out.append("    \"background\": theme.background,\n");
        out.append("    \"commands\": ui.commands(root),\n");
        out.append("    \"tree\": ui.describe(root),\n");
        out.append("  }));\n");
        out.append("}\n");
        return out.toString();
    }

    /** The state variable each toggle and slider reads and writes. */
    private static Map<Widget, String> stateNames(Widget root) {
        Map<Widget, String> names = new LinkedHashMap<>();
        int[] next = {0};
        visit(root, names, next);
        return names;
    }

    private static void visit(Widget widget, Map<Widget, String> names, int[] next) {
        if (hasState(widget.getKind())) {
            names.put(widget, "checked" + next[0]++);
        } else if (hasValue(widget.getKind())) {
            names.put(widget, "value" + next[0]++);
        }
        for (Widget child : widget.getChildren()) {
            visit(child, names, next);
        }
    }

    /** The callback a stateful widget gets: store the value; the view effect rebuilds. */
    private static String stateCallback(String name, String parameter, String type) {
        return "(" + parameter + ": " + type + ") => { "
                + name + ".set(" + parameter + "); }";
    }

    private static String expression(Widget widget, String indent, Map<Widget, String> names) {
        switch (widget.getKind()) {
            case "Column":
                return container("ui.Column(theme.spacingMedium, [", widget, indent, names);
            case "Row":
                return container("ui.Row(theme.spacingSmall, [", widget, indent, names);
            case "Text":
                return "ui.Text(" + quote(widget.getText()) + ", theme.fontBody)";
            case "Button":
                return "ui.Button(" + quote(widget.getText()) + ", () => { })";
            case "Checkbox":
                return "ui.Checkbox(" + quote(widget.getText()) + ", " + names.get(widget) + ".get()"
                        + ", " + stateCallback(names.get(widget), "checked", "bool") + ")";
            case "TextField":
                return "ui.TextField(\"\", " + quote(widget.getText())
                        + ", (value: string) => { })";
            case "Switch":
                return "ui.Switch(" + quote(widget.getText()) + ", " + names.get(widget) + ".get()"
                        + ", " + stateCallback(names.get(widget), "checked", "bool") + ")";
            case "Slider":
                return "ui.Slider(0, 100, " + names.get(widget) + ".get()"
                        + ", " + stateCallback(names.get(widget), "value", "int") + ")";
            case "ProgressBar":
                return "ui.ProgressBar(50, 100)";
            case "Link":
                return "ui.Link(" + quote(widget.getText()) + ", () => { })";
            case "Badge":
                return "ui.Badge(" + quote(widget.getText()) + ")";
            case "Avatar":
                return "ui.Avatar(" + quote(widget.getText()) + ")";
            case "Chip":
                return "ui.Chip(" + quote(widget.getText()) + ", " + names.get(widget) + ".get()"
                        + ", " + stateCallback(names.get(widget), "selected", "bool") + ")";
            case "Alert":
                return "ui.Alert(" + quote(widget.getText()) + ", nil)";
            case "Skeleton":
                return "ui.Skeleton(120, 16)";
            case "EmptyState":
                return "ui.EmptyState(" + quote(widget.getText())
                        + ", \"Nothing here yet.\", nil)";
            case "Divider":
                return "ui.Divider()";
            case "Spinner":
                return "ui.Spinner()";
            case "Card":
                return singleChild("ui.Card(" + quote(widget.getText()) + ",", widget, indent, names);
            case "Panel":
                return singleChild("ui.Panel(theme.surface, theme.spacingMedium,", widget, indent,
                        names);
            case "Spacer":
                return "ui.Spacer(8)";
            default:
                throw new IllegalStateException("no program for '" + widget.getKind() + "'");
        }
    }

    private static String container(String head, Widget widget, String indent,
            Map<Widget, String> names) {
        List<Widget> children = widget.getChildren();
        if (children.isEmpty()) {
            return head + "])";
        }
        StringBuilder out = new StringBuilder(head).append('\n');
        String inner = indent + "  ";
        for (Widget child : children) {
            out.append(inner).append(expression(child, inner, names)).append(",\n");
        }
        return out.append(indent).append("])").toString();
    }

    private static String singleChild(String head, Widget widget, String indent,
            Map<Widget, String> names) {
        String inner = indent + "  ";
        String child = widget.getChildren().isEmpty()
                ? "ui.Spacer(0)"
                : expression(widget.getChildren().get(0), inner, names);
        return head + "\n" + inner + child + ")";
    }

    private static String quote(String text) {
        String value = text == null ? "" : text;
        return '"' + value.replace("\\", "\\\\").replace("\"", "\\\"") + '"';
    }
}
