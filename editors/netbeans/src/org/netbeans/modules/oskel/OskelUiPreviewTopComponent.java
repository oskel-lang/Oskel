package org.netbeans.modules.oskel;

import java.awt.BasicStroke;
import java.awt.BorderLayout;
import java.awt.Color;
import java.awt.Dimension;
import java.awt.Graphics;
import java.awt.Graphics2D;
import java.awt.Rectangle;
import java.awt.event.MouseAdapter;
import java.awt.event.MouseEvent;
import java.awt.image.BufferedImage;
import javax.swing.BorderFactory;
import javax.swing.JLabel;
import javax.swing.JPanel;
import javax.swing.JScrollPane;
import javax.swing.JSplitPane;
import javax.swing.JTextArea;
import javax.swing.JTree;
import javax.swing.SwingUtilities;
import javax.swing.event.TreeSelectionEvent;
import javax.swing.tree.DefaultMutableTreeNode;
import javax.swing.tree.DefaultTreeModel;
import javax.swing.tree.TreePath;
import org.openide.windows.TopComponent;

/**
 * The UI preview: the display list a program produced, painted with Java2D,
 * with the widget tree and an inspector beside it.
 *
 * <p>It is a read-only view of what the program asked for -- the geometry, the
 * order and the text -- not a live widget editor yet. Selecting a node (on the
 * canvas or in the tree) outlines it and shows its properties; re-running the
 * program is how a change is seen, which keeps the file the only source of
 * truth.
 */
public final class OskelUiPreviewTopComponent extends TopComponent {

    private static final Color SELECTION = new Color(0x2D7FF9);
    private static final Color SELECTION_FILL = new Color(0x40, 0x2D, 0x7F, 0xF9);

    private final JLabel status = new JLabel();
    private final JTextArea inspector = new JTextArea(8, 30);

    private OskelUiPreview preview;
    private JTree tree;
    private ImagePanel canvas;
    private OskelUiPreview.Node selected;
    private boolean syncing;

    private OskelUiPreviewTopComponent() {
        setLayout(new BorderLayout());
        status.setBorder(BorderFactory.createEmptyBorder(4, 8, 4, 8));
        add(status, BorderLayout.NORTH);
        inspector.setEditable(false);
        inspector.setFont(new java.awt.Font(java.awt.Font.MONOSPACED, java.awt.Font.PLAIN, 12));
        inspector.setText("Select a widget.");
        setFocusable(true);
    }

    /** Opens a tab with the preview of {@code title}. */
    public static void show(OskelUiPreview preview, String title) {
        OskelUiPreviewTopComponent component = new OskelUiPreviewTopComponent();
        component.setName(title);
        component.setDisplayName("UI: " + title);
        component.setToolTipText("Oskel UI preview of " + title);
        component.setPreview(preview);
        component.open();
        component.requestActive();
    }

    private void setPreview(OskelUiPreview preview) {
        this.preview = preview;
        BufferedImage image = OskelUiPainter.render(preview);
        canvas = new ImagePanel(image);
        canvas.addMouseListener(new MouseAdapter() {
            @Override
            public void mousePressed(MouseEvent event) {
                select(OskelUiPreview.hitTest(preview.getTree(), event.getX(), event.getY()));
            }
        });

        JScrollPane scroll = new JScrollPane(canvas);
        scroll.setBorder(BorderFactory.createEmptyBorder());
        if (preview.getTree() != null) {
            tree = new JTree(new DefaultTreeModel(row(preview.getTree())));
            tree.setRootVisible(true);
            tree.setShowsRootHandles(true);
            tree.addTreeSelectionListener(this::treeSelectionChanged);
            JSplitPane split = new JSplitPane(JSplitPane.HORIZONTAL_SPLIT,
                    new JScrollPane(tree), scroll);
            split.setResizeWeight(0.25);
            add(split, BorderLayout.CENTER);
        } else {
            add(scroll, BorderLayout.CENTER);
        }
        JScrollPane details = new JScrollPane(inspector);
        details.setPreferredSize(new Dimension(0, 160));
        add(details, BorderLayout.SOUTH);
        revalidate();
        repaint();
        status.setText(preview.getWidth() + " x " + preview.getHeight() + ", "
                + preview.getCommands().size() + " commands");
    }

    private void treeSelectionChanged(TreeSelectionEvent event) {
        if (syncing) {
            return;
        }
        TreePath path = event.getPath();
        if (path == null) {
            select(null);
            return;
        }
        Object row = ((DefaultMutableTreeNode) path.getLastPathComponent()).getUserObject();
        if (row instanceof OskelUiPreview.Node) {
            select((OskelUiPreview.Node) row, false);
        }
    }

    /** Selects {@code node} everywhere: the outline, the tree and the inspector. */
    private void select(OskelUiPreview.Node node) {
        select(node, true);
    }

    private void select(OskelUiPreview.Node node, boolean syncTree) {
        selected = node;
        if (canvas != null) {
            canvas.setSelected(node);
        }
        inspector.setText(node == null ? "Select a widget." : preview.inspectorFor(node));
        if (syncTree && node != null && tree != null) {
            DefaultMutableTreeNode row = findRow((DefaultMutableTreeNode) tree.getModel().getRoot(),
                    node);
            if (row != null) {
                syncing = true;
                try {
                    TreePath path = new TreePath(row.getPath());
                    tree.setSelectionPath(path);
                    tree.scrollPathToVisible(path);
                } finally {
                    syncing = false;
                }
            }
        }
    }

    private static DefaultMutableTreeNode findRow(DefaultMutableTreeNode row,
            OskelUiPreview.Node node) {
        if (row.getUserObject() == node) {
            return row;
        }
        for (int i = 0; i < row.getChildCount(); i++) {
            DefaultMutableTreeNode found = findRow((DefaultMutableTreeNode) row.getChildAt(i), node);
            if (found != null) {
                return found;
            }
        }
        return null;
    }

    private static DefaultMutableTreeNode row(OskelUiPreview.Node node) {
        DefaultMutableTreeNode row = new DefaultMutableTreeNode(node);
        for (OskelUiPreview.Node child : node.getChildren()) {
            row.add(row(child));
        }
        return row;
    }

    /** Draws the rendered image, with the selected node outlined over it. */
    private static final class ImagePanel extends JPanel {

        private final BufferedImage image;
        private OskelUiPreview.Node selected;

        ImagePanel(BufferedImage image) {
            this.image = image;
            setBackground(new Color(0x202020));
            setPreferredSize(new Dimension(image.getWidth(), image.getHeight()));
            setToolTipText("Click a widget to inspect it.");
        }

        void setSelected(OskelUiPreview.Node node) {
            selected = node;
            SwingUtilities.invokeLater(this::repaint);
        }

        @Override
        protected void paintComponent(Graphics graphics) {
            super.paintComponent(graphics);
            graphics.drawImage(image, 0, 0, null);
            if (selected == null) {
                return;
            }
            Graphics2D g = (Graphics2D) graphics.create();
            try {
                Rectangle box = new Rectangle(selected.getX(), selected.getY(),
                        selected.getW(), selected.getH());
                g.setColor(SELECTION_FILL);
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
