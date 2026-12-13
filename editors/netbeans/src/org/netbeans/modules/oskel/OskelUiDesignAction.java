package org.netbeans.modules.oskel;

import java.awt.event.ActionEvent;
import java.awt.event.ActionListener;
import java.io.File;
import org.openide.awt.ActionID;
import org.openide.awt.ActionReference;
import org.openide.awt.ActionReferences;
import org.openide.awt.ActionRegistration;
import org.openide.awt.StatusDisplayer;
import org.openide.filesystems.FileUtil;
import org.openide.loaders.DataObject;
import org.openide.util.NbBundle;

/**
 * "Design UI" on an Oskel source: opens the designer beside it.
 *
 * <p>The designer starts from a small default tree and exports a program into
 * the source's folder -- {@code <name>-ui.oskl} and never over an existing
 * file -- so the design is a starting point the user keeps editing, not a
 * hidden document format.
 */
@ActionID(category = "Oskel", id = "org.netbeans.modules.oskel.OskelUiDesignAction")
@ActionRegistration(displayName = "#CTL_DesignUi")
@ActionReferences({
    @ActionReference(path = "Editors/Popup", position = 1501),
    @ActionReference(path = "Actions/Oskel", position = 1501)
})
@NbBundle.Messages({
    "CTL_DesignUi=Design UI",
    "MSG_DesignNoFile=Oskel: the file is not on disk, so there is nowhere to export"
})
public final class OskelUiDesignAction implements ActionListener {

    private final DataObject dataObject;

    public OskelUiDesignAction(DataObject dataObject) {
        this.dataObject = dataObject;
    }

    @Override
    public void actionPerformed(ActionEvent event) {
        File source = FileUtil.toFile(dataObject.getPrimaryFile());
        if (source == null) {
            StatusDisplayer.getDefault().setStatusText(Bundle.MSG_DesignNoFile());
            return;
        }
        File folder = source.getParentFile();
        String name = source.getName();
        int dot = name.lastIndexOf('.');
        String base = dot < 0 ? name : name.substring(0, dot);
        OskelUiDesignerTopComponent.show(folder, OskelOptions.compilerFor(folder), base);
    }
}
