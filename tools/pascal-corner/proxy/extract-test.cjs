const fs=require("fs");
const code=fs.readFileSync("proxy.cpp","utf8");
const part=(start,end)=>{
 const a=code.indexOf(start), b=code.indexOf(end,a);
 if(a<0||b<0) throw Error(start);
 return code.slice(a,b);
};
fs.mkdirSync("out",{recursive:true});
fs.writeFileSync("out/bindings.h",part("static constexpr GUID meshPsoTag","\n}",).concat("\n}\n",part("static std::shared_mutex g_psoMu","\n}"),"\n}\n", part("static bool SameMeshLayout","static bool CornerBind")));
