// Ghidra headless script: DumpDecomp.java <out.c> <name-regex|all|named> [address-list]
// Decompiles functions of the database and writes them as one C file, each with its address and name.
//   name-regex  Java regex matched (case-insensitive, find) against the function name
//   named       every function that has a name other than FUN_xxxxxxxx
//   all         every function
// Decompiler output is Ghidra's reading of the code: types and field names are only as good as the database.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import java.io.PrintWriter;
import java.util.regex.Pattern;

public class DumpDecomp extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String what = args[1];
        Pattern re = what.equals("all") || what.equals("named") ? null : Pattern.compile(what, Pattern.CASE_INSENSITIVE);
        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(currentProgram);
        int done = 0, failed = 0;
        try (PrintWriter out = new PrintWriter(args[0])) {
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
            while (it.hasNext() && !monitor.isCancelled()) {
                Function f = it.next();
                String name = f.getName();
                boolean auto = name.startsWith("FUN_");
                if (what.equals("named") ? auto : (re != null ? !re.matcher(name).find() : false)) continue;
                DecompileResults r = decomp.decompileFunction(f, 60, monitor);
                if (r == null || !r.decompileCompleted() || r.getDecompiledFunction() == null) { failed++; continue; }
                out.printf("/* %08x %s, %d bytes */%n%s%n", f.getEntryPoint().getOffset(), name,
                    f.getBody().getNumAddresses(), r.getDecompiledFunction().getC());
                done++;
            }
        }
        println("decompiled " + done + " functions, " + failed + " failed");
    }
}
