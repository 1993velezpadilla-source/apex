// Read-only batch pseudocode export for a user-supplied native plugin.
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
public class ApexExportPluginPseudocode extends GhidraScript {
 public void run() throws Exception {
  Path out=Paths.get(getScriptArgs()[0]);Files.createDirectories(out);
  DecompInterface d=new DecompInterface();d.openProgram(currentProgram);
  int success=0,failed=0,external=0;
  try(PrintWriter inventory=new PrintWriter(Files.newBufferedWriter(out.resolve("functions.tsv"),StandardCharsets.UTF_8))){
   inventory.println("address\tname\tsize\tstatus");
   FunctionIterator it=currentProgram.getFunctionManager().getFunctions(true);
   while(it.hasNext()&&!monitor.isCancelled()){
    Function f=it.next();String status;
    if(f.isExternal()){external++;status="external";}
    else{
     DecompileResults r=d.decompileFunction(f,15,monitor);
     if(r.decompileCompleted() && r.getDecompiledFunction()!=null){
      Files.writeString(out.resolve(f.getEntryPoint()+".c"),r.getDecompiledFunction().getC(),StandardCharsets.UTF_8);success++;status="pseudocode";
     }else{failed++;status="unresolved";}
    }
    inventory.println(f.getEntryPoint()+"\t"+f.getName()+"\t"+f.getBody().getNumAddresses()+"\t"+status);
   }
  }finally{d.dispose();}
  println("PLUGIN_DECOMPILE pseudocode="+success+" unresolved="+failed+" external="+external);
 }
}
