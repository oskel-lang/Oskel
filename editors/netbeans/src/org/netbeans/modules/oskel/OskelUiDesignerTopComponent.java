package org.netbeans.modules.oskel;

import java.awt.BasicStroke;
import java.awt.BorderLayout;
import java.awt.Color;
import java.awt.Dimension;
import java.awt.Graphics;
import java.awt.Graphics2D;
import java.awt.GridLayout;
import java.awt.Rectangle;
import java.awt.event.MouseAdapter;
import java.awt.event.MouseEvent;
import java.awt.image.BufferedImage;
import java.io.File;
import java.io.IOException;
import java.util.List;
import javax.swing.BorderFactory;
import javax.swing.DefaultListModel;
import javax.swing.JButton;
import javax.swing.JLabel;
import javax.swing.JList;
import javax.swing.JPanel;
import javax.swing.JScrollPane;
import javax.swing.JSplitPane;
import javax.swing.JTextField;
import javax.swing.JTree;
import javax.swing.SwingUtilities;
import javax.swing.event.TreeSelectionEvent;
import javax.swing.tree.DefaultMutableTreeNode;
import javax.swing.tree.DefaultTreeModel;
import javax.swing.tree.TreePath;
import org.openide.cookies.OpenCookie;
import org.openide.filesystems.FileUtil;
import org.openide.loaders.DataObject;
import org.openide.windows.TopComponent;

/**
 * The UI designer: a palette, the canvas the design lays out and the widget
 * tree, with "Export to Oskel" writing the program that builds it.
 *
 * <p>Every edit writes the program {@link OskelUiDesign} generates, runs it
 * with {@code --dump} and paints what the program printed. The canvas is
 * therefore the real layout -- the same {@code std.ui} the exported file uses --
 * and the designer never re-implements a widget.
 */
public final class OskelUiDesignerTopComponent extends TopComponent {

    private static final int WIDTH = 320;
    private static final int HEIGHT = 200;
    private static final Color SELECTION = new Color(0x2D7FF9);

    private final File folder;
    private final File compiler;
    private final String base;

    private OskelUiDesign.Widget root;
    private OskelUiDesign.Widget selected;
    private OskelUiPreview preview;

    private final JList<String> palette;
    private final JLabel status = new JLabel("Laying out...");
    private final JTextField label = new JTextField();
    private final Canvas canvas = new Canvas();
    private final JButton add = new JButton("Add");
    private final JButton delete = new JButton("Delete");
    private final JButton up = new JButton("Up");
    private final JButton down = new JButton("Down");
    private final JButton duplicate = new JButton("Duplicate");
    private final JButton export = new JButton("Export to Oskel");
    private final JTree tree;
    private boolean syncing;

    private OskelUiDesignerTopComponent(File folder, File compiler, String base) {
        this.folder = folder;
        this.compiler = compiler;
        this.base = base;
        this.root = OskelUiDesign.root();
        this.selected = root;
        this.tree = new JTree(new DefaultTreeModel(row(root)));
        this.palette = new JList<>(kinds());
        setLayout(new BorderLayout());

        tree.setRootVisible(true);
        tree.setShowsRootHandles(true);
        tree.addTreeSelectionListener(this::treeSelectionChanged);
        palette.setSelectedIndex(0);
        palette.setBorder(BorderFactory.createTitledBorder("Widgets"));

        JPanel buttons = new JPanel(new GridLayout(2, 3, 4, 4));
        buttons.add(add);
        buttons.add(delete);
        buttons.add(up);
        buttons.add(down);
        buttons.add(duplicate);
        buttons.add(export);

        JPanel left = new JPanel(new BorderLayout());
        left.add(new JScrollPane(palette), BorderLayout.CENTER);
        left.add(buttons, BorderLayout.SOUTH);

        JPanel right = new JPanel(new BorderLayout());
        right.add(new JScrollPane(tree), BorderLayout.NORTH);
        right.add(new JScrollPane(canvas), BorderLayout.CENTER);

        JSplitPane split = new JSplitPane(JSplitPane.HORIZONTAL_SPLIT, left, right);
        split.setResizeWeight(0.3);
        add(split, BorderLayout.CENTER);
        add(label, BorderLayout.SOUTH);
        add(status, BorderLayout.NORTH);

        add.addActionListener(event -> addWidget());
        delete.addActionListener(event -> deleteWidget());
        up.addActionListener(event -> moveWidget(-1));
        down.addActionListener(event -> moveWidget(1));
        duplicate.addActionListener(event -> duplicateWidget());
        export.addActionListener(event -> exportDesign());
        label.addActionListener(event -> renameWidget());
        label.setBorder(BorderFactory.createTitledBorder("Label (Enter applies)"));
        canvas.addMouseListener(new MouseAdapter() {
            @Override
            public void mousePressed(MouseEvent event) {
                canvasClicked(event.getX(), event.getY());
            }
        });
        setFocusable(true);
        refresh();
    }

    /** Opens a designer for {@code folder}, exporting beside {@code base}. */
    public static void show(File folder, File compiler, String base) {
        OskelUiDesignerTopComponent component =
                new OskelUiDesignerTopComponent(folder, compiler, base);
        component.setName("ui-design");
        component.setDisplayName("UI Design: " + (base.isEmpty() ? "untitled" : base));
        component.setToolTipText("Design an Oskel UI and export it as a program");
        component.open();
        component.requestActive();
        component.rerender();
    }

    private static DefaultListModel<String> kinds() {
        DefaultListModel<String> model = new DefaultListModel<>();
        for (String kind : OskelUiDesign.kinds()) {
            model.addElement(kind);
        }
        return model;
    }

    private void addWidget() {
        String kind = palette.getSelectedValue();
        if (selected == null || kind == null) {
            return;
        }
        OskelUiDesign.Widget parent = OskelUiDesign.acceptsChildren(selected.getKind())
                ? selected : OskelUiDesign.parentOf(root, selected);
        if (parent == null) {
            parent = root;
        }
        try {
            selected = OskelUiDesign.add(parent, kind);
        } catch (IllegalArgumentException ex) {
            status.setText(ex.getMessage());
            return;
        }
        rerender();
    }

    private void deleteWidget() {
        if (selected == null || selected == root) {
            status.setText("The root widget cannot be deleted.");
            return;
        }
        OskelUiDesign.Widget parent = OskelUiDesign.parentOf(root, selected);
        if (parent != null && OskelUiDesign.maxChildren(parent.getKind()) == 1) {
            status.setText(parent.getKind() + " keeps one child; add a widget to replace it.");
            return;
        }
        OskelUiDesign.remove(root, selected);
        selected = parent == null ? root : parent;
        rerender();
    }

    private void moveWidget(int delta) {
        if (selected != null) {
            OskelUiDesign.move(root, selected, delta);
            rerender();
        }
    }

    private void duplicateWidget() {
        OskelUiDesign.Widget copy = selected == null ? null
                : OskelUiDesign.duplicate(root, selected);
        if (copy == null) {
            status.setText(selected == root
                    ? "The root widget cannot be duplicated."
                    : "That container keeps one child.");
            return;
        }
        selected = copy;
        rerender();
    }

    /** A canvas click selects the widget under the point and interacts with it. */
    private void canvasClicked(int x, int y) {
        if (preview == null) {
            return;
        }
        OskelUiPreview.Node hit = OskelUiPreview.hitTest(preview.getTree(), x, y);
        OskelUiDesign.Widget widget = OskelUiDesigner.widgetFor(root, preview, hit);
        if (widget == null) {
            return;
        }
        selected = widget;
        if (OskelUiDesign.interact(widget, hit.getX(), hit.getW(), x)) {
            rerender();
        } else {
            refresh();
        }
    }

    private void renameWidget() {
        if (selected != null && OskelUiDesign.hasText(selected.getKind())) {
            selected.setText(label.getText());
            rerender();
        }
    }

    private void exportDesign() {
        File target = OskelUiDesigner.freeTarget(folder, base);
        try {
            OskelUiDesigner.export(root, WIDTH, HEIGHT, target);
        } catch (IOException ex) {
            status.setText("Export failed: " + ex.getMessage());
            return;
        }
        status.setText("Exported " + target.getName());
        openInEditor(target);
    }

    private static void openInEditor(File file) {
        try {
            OpenCookie open = DataObject.find(FileUtil.toFileObject(file)).getLookup()
                    .lookup(OpenCookie.class);
            if (open != null) {
                open.open();
            }
        } catch (IOException ex) {
            // The file is written; opening it is a convenience, not the export.
        }
    }

    /** Writes the program, runs it and paints the dump, off the event thread. */
    private void rerender() {
        final OskelUiDesign.Widget snapshot = root;
        final OskelUiDesign.Widget keep = selected;
        status.setText("Laying out...");
        refresh();
        Thread worker = new Thread(() -> {
            OskelUiPreview rendered;
            try {
                rendered = OskelUiDesigner.render(snapshot, WIDTH, HEIGHT, compiler, folder);
            } catch (IOException ex) {
                SwingUtilities.invokeLater(() -> status.setText("Layout failed: " + ex.getMessage()));
                return;
            }
            SwingUtilities.invokeLater(() -> {
                if (root != snapshot) {
                    return;
                }
                preview = rendered;
                selected = keep;
                refresh();
                status.setText(WIDTH + " x " + HEIGHT + ", "
                        + rendered.getCommands().size() + " commands");
            });
        }, "oskel-ui-design");
        worker.setDaemon(true);
        worker.start();
    }

    /** Rebuilds the tree, the canvas and the buttons from the current model. */
    private void refresh() {
        syncing = true;
        try {
            tree.setModel(new DefaultTreeModel(row(root)));
            DefaultMutableTreeNode row = findRow((DefaultMutableTreeNode) tree.getModel().getRoot(),
                    selected);
            if (row != null) {
                tree.setSelectionPath(new TreePath(row.getPath()));
            }
        } finally {
            syncing = false;
        }
        canvas.set(preview,
                preview == null ? null : OskelUiDesigner.nodeFor(root, selected, preview));
        boolean editable = selected != null && OskelUiDesign.hasText(selected.getKind());
        label.setEnabled(editable);
        label.setText(editable && selected.getText() != null ? selected.getText() : "");
        add.setEnabled(selected != null);
        delete.setEnabled(selected != null && selected != root);
        up.setEnabled(selected != null && OskelUiDesign.parentOf(root, selected) != null);
        down.setEnabled(selected != null && OskelUiDesign.parentOf(root, selected) != null);
        duplicate.setEnabled(selected != null && selected != root);
        palette.setEnabled(selected != null);
        revalidate();
        repaint();
    }

    private void treeSelectionChanged(TreeSelectionEvent event) {
        if (syncing || event.getPath() == null) {
            return;
        }
        Object row = ((DefaultMutableTreeNode) event.getPath().getLastPathComponent())
                .getUserObject();
        if (row instanceof OskelUiDesign.Widget) {
            selected = (OskelUiDesign.Widget) row;
            refresh();
        }
    }

    private static DefaultMutableTreeNode row(OskelUiDesign.Widget widget) {
        DefaultMutableTreeNode row = new DefaultMutableTreeNode(widget);
        List<OskelUiDesign.Widget> children = widget.getChildren();
        for (OskelUiDesign.Widget child : children) {
            row.add(row(child));
        }
        return row;
    }

    private static DefaultMutableTreeNode findRow(DefaultMutableTreeNode row,
            OskelUiDesign.Widget widget) {
        if (row.getUserObject() == widget) {
            return row;
        }
        for (int i = 0; i < row.getChildCount(); i++) {
            DefaultMutableTreeNode found =
                    findRow((DefaultMutableTreeNode) row.getChildAt(i), widget);
            if (found != null) {
                return found;
            }
        }
        return null;
    }

    /** Paints the laid-out design, outlining the selected widget. */
    private static final class Canvas extends JPanel {

        private BufferedImage image;
        private OskelUiPreview.Node selected;

        Canvas() {
            setBackground(new Color(0x202020));
            setPreferredSize(new Dimension(WIDTH, HEIGHT));
        }

        void set(OskelUiPreview preview, OskelUiPreview.Node node) {
            selected = node;
            image = preview == null ? null : OskelUiPainter.render(preview);
            repaint();
        }

        @Override
        protected void paintComponent(Graphics graphics) {
            super.paintComponent(graphics);
            if (image == null) {
                return;
            }
            graphics.drawImage(image, 0, 0, null);
            if (selected == null) {
                return;
            }
            Graphics2D g = (Graphics2D) graphics.create();
            try {
                Rectangle box = new Rectangle(selected.getX(), selected.getY(),
                        selected.getW(), selected.getH());
                g.setColor(new Color(0x40, 0x2D, 0x7F, 0xF9));
                g.fill(box);
                g.setColor(SELECTION);
                g.setStroke(new BasicStroke(2f));
                g.draw(box);
            } finally {
                g.dispose();
            }
        }
    }
}
