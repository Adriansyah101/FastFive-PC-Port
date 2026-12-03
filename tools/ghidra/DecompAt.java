import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

import java.io.FileWriter;
import java.io.PrintWriter;

public class DecompAt extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        try (PrintWriter out = new PrintWriter(new FileWriter(a[0], true))) {
            for (int i = 1; i < a.length; i++) {
                Address ad = toAddr(Long.parseLong(a[i].replace("0x", ""), 16));
                Function f = getFunctionContaining(ad);
                if (f == null) {
                    disassemble(ad);
                    f = createFunction(ad, null);
                }
                if (f == null) {
                    out.println("// no function at " + ad);
                    continue;
                }
                DecompileResults r = di.decompileFunction(f, 120, monitor);
                out.println("// ==== " + f.getName() + " @ " + f.getEntryPoint() + " (asked " + ad + ")");
                out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// failed: " + r.getErrorMessage());
            }
        }
        di.dispose();
    }
}
