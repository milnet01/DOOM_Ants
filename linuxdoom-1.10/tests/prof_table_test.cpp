// prof_table_test.cpp — DOOM-0575: the profiler's printed lines put each time under its
// own name, and its passes add up.
//
// r_vulkan.cpp sums each pass into a numbered bucket and prints the buckets by number.
// If a label, a bucket or a pass's end moves alone, the line still prints and looks
// right, and a performance gate reads the wrong pass. So, read from the source:
//
//   1. The top passes follow each other from the frame's first stamp to its last, and
//      the traced view's inner six exactly fill the denoise and post pass.
//   2. No two passes share a bucket.
//   3. Each label a line prints is given the bucket of the pass it names.
//
// Build/run: `make test` (from linuxdoom-1.10/). No GPU.
#include "wiring_util.h"

#include <map>
#include <regex>
#include <set>
#include <string>
#include <vector>

struct Row { std::string name; int depth, bucket; std::string from, to; };

static std::vector<Row> table (const std::string& src, const char* name)
{
    std::vector<Row> rows;
    const size_t a = src.find (std::string (name) + "[] = {");
    check (a != std::string::npos, name);
    if (a == std::string::npos)
	return rows;
    const std::string body = src.substr (a, src.find ("};", a) - a);
    const std::regex row ("\\{\\s*\"(\\w+)\",\\s*(\\d+),\\s*(\\d+),\\s*(\\w+),\\s*(\\w+)\\s*\\}");
    for (std::sregex_iterator i (body.begin (), body.end (), row), end; i != end; ++i)
	rows.push_back ({ (*i)[1], std::stoi ((*i)[2]), std::stoi ((*i)[3]), (*i)[4], (*i)[5] });
    return rows;
}

// The passes at `depth` run end to end from `first` to `last`.
static void chain (const std::vector<Row>& rows, int depth, const std::string& first,
		   const std::string& last, const char* what)
{
    std::string at = first;
    bool ok = true;

    for (const Row& r : rows)
	if (r.depth == depth)
	{
	    ok = ok && r.from == at;
	    at = r.to;
	}
    check (ok && at == last, what);
}

static void own_buckets (const std::vector<Row>& rows, size_t slots, const char* what)
{
    std::set<int> seen;
    bool ok = true;

    for (const Row& r : rows)
	ok = seen.insert (r.bucket).second && r.bucket < (int)slots && ok;
    check (ok && !rows.empty (), what);
}

// The printf that starts with `tag`: its labels before each %.2f, and the numbers of
// `array` its arguments read, both in order.
static bool line (const std::string& src, const std::string& tag, const std::string& array,
		  std::vector<std::string>* labels, std::vector<int>* index)
{
    const size_t a = src.find ("\"" + tag);
    const size_t e = src.find (");", a);
    if (a == std::string::npos || e == std::string::npos)
	return false;
    const std::string call = src.substr (a, e - a);
    std::string text;
    bool in = false;
    for (char c : call)
    {
	if (c == '"') in = !in;
	else if (in) text += c;
    }
    const std::regex label ("([\\w+-]+) %\\.2f"), arg (array + "\\[(\\d+)\\]");
    for (std::sregex_iterator i (text.begin (), text.end (), label), end; i != end; ++i)
	labels->push_back ((*i)[1]);
    for (std::sregex_iterator i (call.begin (), call.end (), arg), end; i != end; ++i)
	index->push_back (std::stoi ((*i)[1]));
    return true;
}

static void printed (const std::string& src, const char* tag, const std::vector<Row>& rows,
		     const std::map<std::string, std::string>& alias, const char* what)
{
    std::vector<std::string> labels;
    std::vector<int> index;
    bool ok = line (src, tag, "profMs", &labels, &index)
	&& labels.size () == index.size () && labels.size () == rows.size ();

    for (size_t i = 0; ok && i < labels.size (); i++)
    {
	const auto a = alias.find (labels[i]);
	const std::string name = a == alias.end () ? labels[i] : a->second;
	bool found = false;
	for (const Row& r : rows)
	    found = found || (r.name == name && r.bucket == index[i]);
	if (!found)
	    std::printf ("    label \"%s\" prints bucket %d\n", labels[i].c_str (), index[i]);
	ok = ok && found;
    }
    check (ok, what);
}

int main ()
{
    const std::string src = scrape_strip_comments (slurp ("r_vulkan.cpp"));
    const std::vector<Row> raster = table (src, "kRasterPasses");
    const std::vector<Row> rt = table (src, "kRtPasses");

    chain (raster, 0, "TS_RASTER_START", "TS_HUD_END", "the rasterised passes cover the frame end to end");
    chain (rt, 0, "TS_TRACE_START", "TS_BLIT_END", "the traced passes cover the frame end to end");
    for (const Row& r : rt)
	if (r.name == "denoise_post")
	    chain (rt, 1, r.from, r.to, "the inner passes exactly fill denoise_post");

    own_buckets (raster, 10, "each rasterised pass has its own bucket");
    own_buckets (rt, 10, "each traced pass has its own bucket");

    printed (src, "[raster_profile]", raster, {}, "the rasterised line names each bucket's own pass");
    printed (src, "[rt_profile]", rt,
	     { { "megakernel", "trace" }, { "denoise+post+taau", "denoise_post" } },
	     "the traced line names each bucket's own pass");

    std::vector<std::string> labels;
    std::vector<int> index;
    check (line (src, "[cpu_profile]", "cpuMs", &labels, &index)
	   && labels == std::vector<std::string> ({ "fenceWait", "build", "record", "submit", "present-total" })
	   && index == std::vector<int> ({ 0, 1, 2, 3, 4 }), "the CPU line prints its five sums in order");
    labels.clear ();
    index.clear ();
    check (line (src, "[cpu_build]", "cpuBuildMs", &labels, &index)
	   && labels == std::vector<std::string> ({ "build", "sprites", "lights", "reheight" })
	   && index == std::vector<int> ({ 0, 1, 2 }), "the build line prints its three parts in order");

    // Where each CPU sum is taken.
    const std::string n = nows (src);
    check (n.find ("g.cpuMs[0]+=fenceMs;") != std::string::npos
	   && n.find ("g.cpuMs[1]+=CpuNowMs()-tBuild0;") != std::string::npos
	   && n.find ("g.cpuMs[2]+=tSubmit0-tRecord0;") != std::string::npos
	   && n.find ("g.cpuMs[3]+=tEnd-tSubmit0;") != std::string::npos
	   && n.find ("g.cpuMs[4]+=tEnd-tPresent0;") != std::string::npos, "each CPU sum takes its own interval");
    check (n.find ("g.cpuBuildMs[0]+=CpuNowMs()-tSpr0;") != std::string::npos
	   && n.find ("g.cpuBuildMs[1]+=CpuNowMs()-tL0;") != std::string::npos
	   && n.find ("g.cpuBuildMs[2]+=dt;") != std::string::npos, "each build part takes its own interval");

    check (n.find ("if(cprof&&!g.cprofWasOn)ResetCpuSums(I_GetTimeMS());g.cprofWasOn=cprof;") != std::string::npos,
	   "the CPU sums start afresh when the profiler comes on");

    return check_summary ("prof_table_test");
}
