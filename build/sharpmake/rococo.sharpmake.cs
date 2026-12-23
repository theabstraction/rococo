// rococo.sharpmake.cs
using Sharpmake;
using System;
using System.IO;
using System.Collections.Generic;

namespace Rococo
{
    public static class Roots
    {
        private static string rococoRootPath = null;
        public static string RococoRootPath
        {
            get
            {
                if (rococoRootPath == null)
                {
                    rococoRootPath = Directory.GetCurrentDirectory();
                }

                string rococoPath = Directory.GetCurrentDirectory();
                string rococoGuidFile = Path.Combine(rococoPath, "rococo.guid.txt");
                string guid = File.ReadAllText(rococoGuidFile);
                string officialGuid = "EAF1A643-486F-4019-A3D4-6712BFC9568D";
                if (guid != officialGuid)
                {
                    throw new Exception("Working directory for this script must be the rococo root directory, that contains the rococo guid in rococo.guid.txt " + officialGuid);
                }

                return rococoRootPath;
            }
        }

        // This gives the root of the Rococo.Reflect project. Rather than put it in the rococo directory, it is made a sibling and given its own repo
        // Ultimately FAB requires self-contained repos, and we can't sell the rococo directory through the FAB website since it does not confirm to FAB's directory specification
        // Ergo we have a synchronized subset of Rococo as part of Rococo.Reflect's third-party plugin directories
        public static string RococoReflectPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"..\Rococo.Reflect\");
            }
        }

        public static string RococoProjectPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"build\projects\");
            }
        }

        public static string GetRelativeToProject(string pathName)
        {
            return Util.PathGetRelative(Roots.RococoProjectPath, pathName);
        }

        public static string GetRelativeToRococoRoot(string pathName)
        {
            return Util.PathGetRelative(Roots.RococoRootPath, pathName);
        }

        public static string RococoContentPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"content\");
            }
        }

        public static string RococoSourcePath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"source\rococo\");
            }
        }

        public static string RococoToolsPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"build\tools\");
            }
        }

        public static string RococoTmpPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"gen\temp\");
            }
        }

        public static string RococoLibPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"gen\lib\");
            }
        }


        public static string RococoBinPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"gen\bin\");
            }
        }

        public static string RococoSexyPath
        {
            get
            {
                return Path.Combine(RococoSourcePath, @"sexy\");
            }
        }

        public static string RococoIncludePath
        {
            get
            {
                return Path.Combine(RococoSourcePath, @"include\");
            }
        }

        public static string ThirdPartyPath
        {
            get
            {
                return Path.Combine(Roots.RococoRootPath, @"source\3rd-Party\");
            }
        }
    }

    public static class Local
    {
        public static void SetOptimizations(Project.Configuration config, Sharpmake.Target target)
        {
            if (target.Optimization == Optimization.Debug)
            {
                config.Options.Add(Sharpmake.Options.Vc.Compiler.Inline.Disable);
                //config.Options.Add(Sharpmake.Options.Vc.Compiler.Inline.OnlyInline);
            }
            else
            {
                config.Options.Add(Sharpmake.Options.Vc.Compiler.Inline.AnySuitable);
            }
        }
    }

    public class RococoBaseProject : Project
    {
        public void AddDefaultLibraries(Configuration config)
        {
            config.TargetLibraryPath = Path.Combine(Roots.RococoLibPath, @"[target.Platform]\$(Configuration)\");
        }

        public void Exclude(params string[] names)
        {
            foreach (var name in names)
            {
                SourceFilesExclude.Add(name);
            }
        }

        // Adds a step that runs BennyHill on an sxh file to generate C++ and SXY code.
        //   sxh:                         the sxh file, relative to SourceRootPath\projectRelativeToSourceRoot
        //   xc:                          BennyHill's config (config.xc.sexml, or a legacy config.xc), relative to the same directory as the sxh
        //   sxyInteropSubDir:            where the generated sxy goes, relative to content\scripts\interop\
        //   asPreBuildStep:              true  - legacy: a pre-build event runs build\tools\rococo.sxh.bat, which runs nmake on build\tools\rococo.sxh.mak.
        //                                        Visual Studio's fast up-to-date check does not know about the xc file, so editing only the xc skips the build and the event never runs.
        //                                false - a CustomBuild item on the sxh file, with the xc file (and sexy.bennyhill.exe) as AdditionalInputs and the sxh.inl as Outputs.
        //                                        MSBuild then reruns BennyHill on a normal build (F7) whenever the sxh, the xc or BennyHill itself is newer than the sxh.inl
        //   projectRelativeToSourceRoot: the directory of the sxh file, relative to SourceRootPath
        public void AddSXHFileBuildStep(Configuration conf, Target target, string sxh, string xc, string sxyInteropSubDir, bool asPreBuildStep, string projectRelativeToSourceRoot = "")
        {
            conf.AddPrivateDependency<SexyBennyHillProject>(target);

            if (!sxh.EndsWith(".sxh"))
            {
                throw new Exception("Expecting file " + sxh + " to end with .sxh");
            }

            // BennyHill reads a config ending with .sexml (e.g. config.xc.sexml) with the SEXML config front end, otherwise as a legacy xc file
            if (!xc.EndsWith(".xc.sexml") && !xc.EndsWith(".xc"))
            {
                throw new Exception("Expecting config file " + xc + " to end with .xc.sexml or .xc");
            }

            if (asPreBuildStep)
            {
                string sxhBatch = Path.Combine(Roots.RococoToolsPath, @"rococo.sxh.bat");

                string sxhBatchRelative = Roots.GetRelativeToProject(sxhBatch);
                string cppSrcRelative = Path.Combine(Roots.GetRelativeToRococoRoot(SourceRootPath), projectRelativeToSourceRoot);

                string makeFile = string.Format("{0} $(Configuration) {1} {2} {3} {4}", sxhBatchRelative, cppSrcRelative, sxyInteropSubDir, sxh, xc);
                conf.EventPreBuild.Add(makeFile);
            }
            else
            {
                // The same command line as rococo.sxh.mak:
                //     sexy.bennyhill.exe <sxh-dir>\ <content>\scripts\interop\<sxyInteropSubDir>\ <sxh> <sxh-dir>\<xc>
                // MSBuild runs custom build steps in the project directory (build\projects\) rather than the rococo root, so the paths are relative to the project.
                string sxhDir = Path.Combine(SourceRootPath, projectRelativeToSourceRoot);
                string sxhDirRelative = WithTrailingSlash(Roots.GetRelativeToProject(sxhDir));
                string interopDirRelative = WithTrailingSlash(Roots.GetRelativeToProject(Path.Combine(Roots.RococoContentPath, @"scripts\interop\", sxyInteropSubDir)));
                string xcPath = Path.Combine(sxhDir, xc);
                string xcRelative = Roots.GetRelativeToProject(xcPath);

                // Same exe as BENNY_HILL in rococo.sxh.mak. Not $(OutDir), because the OutDir of a static lib project (e.g. rococo.mplat) is gen\lib\..., not gen\bin\...
                string bennyHill = Path.Combine(Roots.RococoBinPath, target.Platform.ToString(), @"$(Configuration)\sexy.bennyhill.exe");

                // Sharpmake only emits a CustomBuild item for a KeyInput that is one of the project's files, otherwise it silently drops the step.
                // SourceFiles is read-only during configuration, so the project constructor must add the sxh file, e.g. SourceFiles.Add(@"code-gen\ecs.sxh")
                string sxhSourceFile = projectRelativeToSourceRoot.Length == 0 ? sxh : projectRelativeToSourceRoot.TrimEnd('\\') + @"\" + sxh;
                if (!SourceFiles.Contains(sxhSourceFile))
                {
                    throw new Exception("Expecting " + sxhSourceFile + " to be added to the SourceFiles of " + Name + " in its constructor, otherwise Sharpmake drops the custom build step for it");
                }

                var customStep = new Configuration.CustomFileBuildStep
                {
                    KeyInput = Path.Combine(sxhDir, sxh),
                    Output = Path.Combine(sxhDir, sxh + ".inl"), // BennyHill deletes and rewrites this on every run, so it is always newer than the inputs after a successful run
                    Description = "BennyHill: generating C++ and SXY code from " + sxh + " with " + xc,
                    Executable = bennyHill,
                    ExecutableArguments = string.Format("{0} {1} {2} {3}", sxhDirRelative, interopDirRelative, sxh, xcRelative)
                };

                // Sharpmake also adds the Executable to the AdditionalInputs, so a rebuilt sexy.bennyhill.exe regenerates the code too
                customStep.AdditionalInputs.Add(xcPath);

                conf.CustomFileBuildSteps.Add(customStep);
            }
        }

        private static string WithTrailingSlash(string path)
        {
            if (path.EndsWith(@"\") || path.EndsWith("/"))
            {
                return path;
            }

            return path + Path.DirectorySeparatorChar;
        }
    }

    public class RococoProject : RococoBaseProject
    {
        // Note, default to CPP 17 rather than CPP 20, because on VC I had serious issues were internal compiler errors compiling sexy.script when C+ 20 is set
        public void StandardInit(Configuration conf, Target target, Configuration.OutputType type, int CCPVersion = 17, bool importRococoAPI = true, bool importSexyUtilsAP = true, bool importSexml = true)
        {
            conf.Output = type;
            conf.ProjectFileName = "[project.Name]_[target.DevEnv]_[target.Platform]";
            conf.ProjectPath = Roots.RococoProjectPath;
            Local.SetOptimizations(conf, target);

            AddDefaults(conf, target, CCPVersion);

            var excludedFileSuffixes = new List<string>();

            if (target.Platform == Platform.win64)
            {
                excludedFileSuffixes.Add(@"mac");
            }

            conf.Options.Add(Options.Vc.General.DebugInformation.ProgramDatabase);
            conf.Options.Add(Options.Vc.General.WindowsTargetPlatformVersion.Latest);
            conf.SourceFilesBuildExcludeRegex.Add(@"\.*(" + string.Join("|", excludedFileSuffixes.ToArray()) + @")\.cpp$");
            conf.TargetLibraryPath = Path.Combine(Roots.RococoLibPath, @"[target.Platform]\[conf.Name]\");
            conf.Defines.Add("_ROCOCO_WIDECHAR_=wchar_t");
            conf.Defines.Add("ROCOCO_WIDECHAR_IS_WCHAR_T");

            if (importSexml)
            {
                conf.Defines.Add("ROCOCO_SEXML_API=__declspec(dllimport)");
            }

            if (importRococoAPI)
            {
                conf.Defines.Add("ROCOCO_API=__declspec(dllimport)");
            }

            if (importSexyUtilsAP)
            {
                conf.Defines.Add("SEXYUTIL_API=__declspec(dllimport)");
            }
        }

        protected void ImportSexyScriptProject(Configuration conf, Target target)
        {
            conf.AddPublicDependency<SexyScriptProject>(target);
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
        }

        protected RococoProject(string name, string subdir, Platform platform = Platform.win64)
        {
            base.Name = name;
            SetSourcePath(subdir);

            AddTargets(new Target(
                platform,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );
        }

        protected RococoProject(string nameAndSubdirectoryInOneString) : this(nameAndSubdirectoryInOneString, nameAndSubdirectoryInOneString)
        {
        }

        protected void AddDefaults(Configuration conf, Target target, int CPPVersion = 17)
        {
            conf.IncludePaths.Add(Roots.RococoIncludePath);
            conf.IncludePaths.Add(Path.Combine(Roots.RococoSexyPath, @"Common\"));

            switch (CPPVersion)
            {
                case 17:
                    conf.Options.Add(Sharpmake.Options.Vc.Compiler.CppLanguageStandard.CPP17);
                    break;
                default:
                    conf.Options.Add(Sharpmake.Options.Vc.Compiler.CppLanguageStandard.CPP20);
                    break;
            }

            conf.Options.Add(Options.Vc.Compiler.Exceptions.Enable);
            conf.Options.Add(Options.Vc.Compiler.Inline.OnlyInline);

            if (target.Optimization == Optimization.Debug)
            {
                conf.Options.Add(Options.Vc.Compiler.RuntimeLibrary.MultiThreadedDebugDLL);
            }
            else
            {
                conf.Options.Add(Options.Vc.Compiler.RuntimeLibrary.MultiThreadedDLL);
            }

            conf.Options.Add(new Sharpmake.Options.Vc.Compiler.DisableSpecificWarnings("4458", "4201", "4324", "4250"));
            conf.IntermediatePath = Path.Combine(Roots.RococoTmpPath, @"[target.Platform]\$(Configuration)\[project.Name]\");
            conf.TargetPath = Path.Combine(Roots.RococoBinPath, @"[target.Platform]\$(Configuration)\");
        }

        public virtual void SetSourcePath(string subdir)
        {
            if (subdir == null || subdir[0] == 0)
            {
                throw new Exception("Blank subdir");
            }

            if (subdir[0] == '/' || subdir[0] == '\\')
            {
                throw new Exception("The subdirectory must not begin with a directory slash");
            }

            SourceRootPath = Path.Combine(Roots.RococoSourcePath, subdir);
        }
    }

    public class ThirdPartyProject : RococoBaseProject
    {
        // Note, default to CPP 17 rather than CPP 20, because on VC I had serious issues were internal compiler errors compiling sexy.script when C+ 20 is set
        public void StandardInit(Configuration conf, Target target, Configuration.OutputType type, int CCPVersion = 17)
        {
            conf.Output = type;
            conf.ProjectFileName = "[project.Name]_[target.DevEnv]_[target.Platform]";
            conf.ProjectPath = Roots.RococoProjectPath;
            conf.AllowOutputDllCopy = false;

            AddDefaults(conf, target, CCPVersion);

            var excludedFileSuffixes = new List<string>();

            if (target.Platform == Platform.win64)
            {
                excludedFileSuffixes.Add(@"mac");
            }

            conf.Options.Add(Options.Vc.General.WindowsTargetPlatformVersion.Latest);
            conf.SourceFilesBuildExcludeRegex.Add(@"\.*(" + string.Join("|", excludedFileSuffixes.ToArray()) + @")\.cpp$");
            conf.TargetLibraryPath = Path.Combine(Roots.RococoLibPath, @"[target.Platform]\[conf.Name]\");

            Local.SetOptimizations(conf, target);
        }

        protected ThirdPartyProject(string name, string subdir)
        {
            base.Name = name;
            SetSourcePath(subdir);

            AddTargets(new Target(
                Platform.win64,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );
        }

        protected void AddDefaults(Configuration conf, Target target, int CPPVersion = 17)
        {
            switch (CPPVersion)
            {
                case 17:
                    conf.Options.Add(Sharpmake.Options.Vc.Compiler.CppLanguageStandard.CPP17);
                    break;
                default:
                    conf.Options.Add(Sharpmake.Options.Vc.Compiler.CppLanguageStandard.CPP20);
                    break;
            }
            conf.Options.Add(Sharpmake.Options.Vc.Compiler.Exceptions.Enable);
            conf.IntermediatePath = Path.Combine(Roots.RococoTmpPath, @"[target.Name]\[project.Name]\");
            conf.TargetPath = Path.Combine(Roots.RococoBinPath, @"[target.Platform]\[conf.Name]\");
            conf.SolutionFolder = " - Third-Party Projects";
        }

        public virtual void SetSourcePath(string subdir)
        {
            if (subdir == null || subdir[0] == 0)
            {
                throw new Exception("Blank subdir");
            }

            if (subdir[0] == '/' || subdir[0] == '\\')
            {
                throw new Exception("The subdirectory must not begin with a directory slash");
            }

            SourceRootPath = Path.Combine(Roots.ThirdPartyPath, subdir);
        }
    }

    public class SexyProject : RococoProject
    {
        protected SexyProject(string name, string subdir, Platform platform = Platform.win64) : base(name, subdir, platform)
        {
            base.Name = name;
        }

        public override void SetSourcePath(string subdir)
        {
            if (subdir == null || subdir[0] == 0)
            {
                throw new Exception("Blank subdir");
            }

            if (subdir[0] == '/' || subdir[0] == '\\')
            {
                throw new Exception("The subdirectory must not begin with a directory slash");
            }

            SourceRootPath = System.IO.Path.Combine(Roots.RococoSexyPath, subdir);
        }
    }

    public class RococoCSharpProject : CSharpProject
    {
        private void SetSourcePath(string subdir)
        {
            if (subdir == null || subdir[0] == 0)
            {
                throw new Exception("Blank subdir");
            }

            if (subdir[0] == '/' || subdir[0] == '\\')
            {
                throw new Exception("The subdirectory must not begin with a directory slash");
            }

            SourceRootPath = Path.Combine(Roots.RococoSourcePath, subdir);
        }

        protected RococoCSharpProject(string name, string subdir)
        {
            base.Name = name;
            SetSourcePath(subdir);

            RootPath = Roots.RococoRootPath;

            AddTargets(new Target(
                Platform.anycpu,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );

            SourceRootPath = Path.Combine(Roots.RococoSourcePath, Name);
        }

        public virtual void ConfigureAll(Configuration conf, Target target)
        {
            conf.ProjectFileName = "[project.Name]";
            conf.ProjectPath = Roots.RococoProjectPath;
            conf.TargetLibraryPath = Path.Combine(Roots.RococoLibPath, @"[target.Platform]\[conf.Name]\");
            conf.IntermediatePath = Path.Combine(Roots.RococoTmpPath, @"[target.Name]\[project.Name]\");
            conf.TargetPath = Path.Combine(Roots.RococoBinPath, @"[target.Platform]\[conf.Name]\");
        }
    }

    public class SexyCSharpProject : CSharpProject
    {
        private void SetSourcePath(string subdir)
        {
            if (subdir == null || subdir[0] == 0)
            {
                throw new Exception("Blank subdir");
            }

            if (subdir[0] == '/' || subdir[0] == '\\')
            {
                throw new Exception("The subdirectory must not begin with a directory slash");
            }

            SourceRootPath = Path.Combine(Roots.RococoSexyPath, subdir);
        }

        protected SexyCSharpProject(string name, string subdir, Platform platform = Platform.win64)
        {
            base.Name = name;
            SetSourcePath(subdir);

            AddTargets(new Target(
                platform,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );
        }

        public virtual void ConfigureAll(Configuration conf, Target target)
        {
            conf.ProjectFileName = "[project.Name]";
            conf.ProjectPath = Roots.RococoProjectPath;
            conf.TargetLibraryPath = Path.Combine(Roots.RococoLibPath, @"[target.Platform]\[conf.Name]\");
            conf.IntermediatePath = Path.Combine(Roots.RococoTmpPath, @"[target.Name]\[project.Name]\");
            conf.TargetPath = Path.Combine(Roots.RococoBinPath, @"[target.Platform]\[conf.Name]\");
        }
    }

    [Sharpmake.Generate]
    public class RococoUtilsProject : RococoProject
    {
        public RococoUtilsProject() : base("rococo.util")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll, 17, false);
            conf.Defines.Add("ROCOCO_API=__declspec(dllexport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoUtilsTestProject : RococoProject
    {
        public RococoUtilsTestProject() : base("rococo.util.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Console);
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyGen4UnrealProject : RococoProject
    {
        public RococoSexyGen4UnrealProject() : base("unreal-sexy-gen")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Console);

            string sexyFileDir = string.Format(@"{0}RococoUE5SexportTest\Content\rococo-content\scripts\native", Roots.RococoReflectPath);

            string cmdLine = string.Format(@"-UnityBuild -SEXML:{0}\..\Rococo.Reflect\S-API\all-classes.sexml -OUTDIR:{1}\source\rococo\sexy.UE5.API\ -SXYOUTDIR:{2}", Roots.RococoRootPath, Roots.RococoRootPath, sexyFileDir);
            conf.VcxprojUserFile = new Configuration.VcxprojUserFileSettings();
            conf.VcxprojUserFile.LocalDebuggerCommandArguments = cmdLine;
        }
    }

    [Sharpmake.Generate]
    public class RococoIncludeProject : RococoProject
    {
        public RococoIncludeProject() : base("rococo.include", "include")
        {
            SourceFilesExtensions.Add(".h");
            SourceFilesExtensions.Add(".inl");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Utility);
            conf.SolutionFolder = " - Global Headers";
            conf.IntermediatePath = Path.Combine(Roots.RococoTmpPath, @"[target.Name]\[project.Name]\");
        }
    }

    [Sharpmake.Generate]
    public class RococoECSProject : RococoProject
    {
        public RococoECSProject() : base("rococo.ecs")
        {
            SourceFiles.Add(@"..\include\components\rococo.ecs.h");
            SourceFiles.Add(@"code-gen\ecs.sxh");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.Defines.Add("ROCOCO_ECS_API=__declspec(dllexport)");
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.SolutionFolder = "ECS";
            AddSXHFileBuildStep(conf, target, @"ecs.sxh", @"..\..\config.xc.sexml", @"rococo\components", false, @"code-gen");
        }
    }

    [Sharpmake.Generate]
    public class RococoECSTestProject : RococoProject
    {
        public RococoECSTestProject() : base("rococo.ecs.test")
        {
            SourceFiles.Add(@"..\include\components\rococo.ecs.h");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoComponentsAnimationProject>(target);
            conf.AddPublicDependency<RococoComponentsBodyProject>(target);
            conf.AddPublicDependency<RococoComponentsConfigurationProject>(target);
            conf.AddPublicDependency<RococoComponentsSkeletonProject>(target);
            conf.Defines.Add("ROCOCO_ECS_API=__declspec(dllexport)");
            conf.SolutionFolder = "ECS";
        }
    }

    [Sharpmake.Generate]
    public class SexyUE5APILib : RococoProject
    {
        public SexyUE5APILib() : base("sexy.UE5.API")
        {
            SourceFilesExcludeRegex.Add(@"natives.*\.cpp$");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            ImportSexyScriptProject(conf, target);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.Defines.Add("SEXY_MARSHALLING_API=__declspec(dllexport)");
            conf.Defines.Add("TCHAR=wchar_t");
        }
    }

    [Sharpmake.Generate]
    public class RococoComponentsConfigurationProject : RococoProject
    {
        public RococoComponentsConfigurationProject() : base("rococo.component.configuration", @"component.modules\configuration")
        {
            SourceFiles.Add(@"..\..\include\components\rococo.ecs.h");
            SourceFiles.Add(@"code-gen\config.sxh");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoECSProject>(target);
            conf.SolutionFolder = "ECS";
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            AddSXHFileBuildStep(conf, target, @"config.sxh", @"..\..\..\config.xc.sexml", @"rococo\components", false, @"code-gen");
        }
    }

    [Sharpmake.Generate]
    public class RococoComponentsAnimationProject : RococoProject
    {
        public RococoComponentsAnimationProject() : base("rococo.component.animation", @"component.modules\animation")
        {
            SourceFiles.Add(@"..\..\include\components\rococo.ecs.h");
            SourceFiles.Add(@"code-gen\animation.sxh");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoECSProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.SolutionFolder = "ECS";
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            AddSXHFileBuildStep(conf, target, @"animation.sxh", @"..\..\..\config.xc.sexml", @"rococo\components", false, @"code-gen");
        }
    }

    [Sharpmake.Generate]
    public class RococoComponentsBodyProject : RococoProject
    {
        public RococoComponentsBodyProject() : base("rococo.component.body", @"component.modules\body")
        {
            SourceFiles.Add(@"..\..\include\components\rococo.ecs.h");
            SourceFiles.Add(@"code-gen\body.sxh");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoECSProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.SolutionFolder = "ECS";
            AddSXHFileBuildStep(conf, target, @"body.sxh", @"..\..\..\config.xc.sexml", @"rococo\components", false, @"code-gen");
        }
    }

    [Sharpmake.Generate]
    public class RococoComponentsSkeletonProject : RococoProject
    {
        public RococoComponentsSkeletonProject() : base("rococo.component.skeleton", @"component.modules\skeleton")
        {
            SourceFiles.Add(@"..\..\include\components\rococo.ecs.h");
            SourceFiles.Add(@"code-gen\skeleton.sxh");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoECSProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.SolutionFolder = "ECS";
            AddSXHFileBuildStep(conf, target, @"skeleton.sxh", @"..\..\..\config.xc.sexml", @"rococo\components", false, @"code-gen");
        }
    }

    [Sharpmake.Generate]
    public class RococoMathsProject : RococoProject
    {
        public RococoMathsProject() : base("rococo.maths")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);
        }
    }

    [Sharpmake.Generate]
    public class RococoMathsTestProject : RococoProject
    {
        public RococoMathsTestProject() : base("rococo.maths.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoSexInferenceProject>(target);
            conf.AddPublicDependency<RococoMPlatProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoPackagerProject : RococoProject
    {
        public RococoPackagerProject() : base("rococo.packager")
        {
            SetSourcePath(Name);
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
        }
    }


    [Sharpmake.Generate]
    public class RococoHashUpdaterProject : RococoProject
    {
        public RococoHashUpdaterProject() : base("rococo.hash.updater")
        {
            SetSourcePath(Name);
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoDollsProject : RococoProject
    {
        public RococoDollsProject() : base("rococo.dolls")
        {
            SetSourcePath(Name);
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.Defines.Add("ROCOCO_DOLLS_API=__declspec(dllexport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoDollsTestProject : RococoProject
    {
        public RococoDollsTestProject() : base("rococo.dolls.test")
        {
            SetSourcePath(Name);
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoDollsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.Defines.Add("ROCOCO_DOLLS_API=__declspec(dllimport)");
        }
    }

    // Facial modelling: sculpting the face of a doll and its makeovers, with no user interface and no graphics API, so a host app, a game or a third party product can use it. See rococo.face.h
    [Sharpmake.Generate]
    public class RococoFaceProject : RococoProject
    {
        public RococoFaceProject() : base("rococo.face")
        {
            SetSourcePath(Name);
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoDollsProject>(target);
            conf.Defines.Add("ROCOCO_DOLLS_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_FACE_API=__declspec(dllexport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoFaceTestProject : RococoProject
    {
        public RococoFaceTestProject() : base("rococo.face.test")
        {
            SetSourcePath(Name);
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoDollsProject>(target);
            conf.AddPublicDependency<RococoFaceProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.Defines.Add("ROCOCO_DOLLS_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_FACE_API=__declspec(dllimport)");
        }
    }

    // Tailoring: garments drafted to fit a body seen only as capsules (IDollTailoring), cut and sewn by MPlat's IClothTesselator, and the cloth physics that drapes them. No doll system, no renderer. See rococo.tailor.h
    [Sharpmake.Generate]
    public class RococoTailorProject : RococoProject
    {
        public RococoTailorProject() : base("rococo.tailor")
        {
            SetSourcePath(Name);
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.Defines.Add("ROCOCO_TAILOR_API=__declspec(dllexport)");
        }
    }

    // Apparel: shoes, boots, sandals, skinned shirts and skinned trousers fitted to a doll's bind-pose geometry and skeleton, apart from any scene, ECS or renderer. Uses the doll and tailoring interfaces. See rococo.apparel.h
    [Sharpmake.Generate]
    public class RococoApparelProject : RococoProject
    {
        public RococoApparelProject() : base("rococo.apparel")
        {
            SetSourcePath(Name);
            // Shoes are cut with MPlat's rim tesselator and garments with its cloth tesselator, both compiled into this library
            SourceFiles.Add(Path.Combine(SourceRootPath, "..", "rococo.mplat", "mplat.graphics.tess.rim.cpp"));
            SourceFiles.Add(Path.Combine(SourceRootPath, "..", "rococo.mplat", "mplat.graphics.tess.cloth.cpp"));
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoDollsProject>(target);
            conf.AddPublicDependency<RococoTailorProject>(target);
            conf.Defines.Add("ROCOCO_APPAREL_API=__declspec(dllexport)");
            conf.Defines.Add("ROCOCO_TAILOR_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_DOLLS_API=__declspec(dllimport)");
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
        }
    }

    // Apparel rendering: the dressed doll as a whole, the garments' entities and meshes, the outfit, the covered body and the sole lift, built from the doll SEXML. Uses apparel, graphics, the ECS, the body and skeleton components and SEXML. See rococo.apparel.rendering.h
    [Sharpmake.Generate]
    public class RococoApparelRenderingProject : RococoProject
    {
        public RococoApparelRenderingProject() : base("rococo.apparel.rendering")
        {
            SetSourcePath(Name);
            SourceFiles.Add(@"code-gen\dolldresser.sxh"); // The BennyHill interface of the doll dresser component, which Sexy sees as IDollDresser
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoDollsProject>(target);
            conf.AddPublicDependency<RococoTailorProject>(target);
            conf.AddPublicDependency<RococoApparelProject>(target);
            conf.AddPublicDependency<RococoGraphicsProject>(target);
            conf.AddPublicDependency<RococoECSProject>(target);
            conf.AddPublicDependency<RococoComponentsBodyProject>(target);
            conf.AddPublicDependency<RococoComponentsSkeletonProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.Defines.Add("ROCOCO_APPAREL_RENDERING_API=__declspec(dllexport)");
            AddSXHFileBuildStep(conf, target, @"dolldresser.sxh", @"..\..\config.xc.sexml", @"rococo\components", false, @"code-gen");
            conf.Defines.Add("ROCOCO_APPAREL_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TAILOR_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_DOLLS_API=__declspec(dllimport)");
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoSexInferenceProject : RococoProject
    {
        public RococoSexInferenceProject() : base("rococo.sex.inference")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.Defines.Add("ROCOCO_MISC_UTILS_API=__declspec(dllexport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoGraphicsProject : RococoProject
    {
        public RococoGraphicsProject() : base("rococo.graphics")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.Defines.Add("ROCOCO_MISC_UTILS_API=__declspec(dllexport)");
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<LibTiffProject>(target);
            conf.AddPublicDependency<LibJPegProject>(target);
            conf.AddPublicDependency<RococoECSProject>(target);
            conf.AddPublicDependency<RococoComponentsBodyProject>(target);
            conf.AddPublicDependency<RococoComponentsAnimationProject>(target);
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllexport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoWindowsProject : RococoProject
    {
        public RococoWindowsProject() : base("rococo.windows")
        {
            SourceFiles.Add("rococo.windows.rc");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoGraphicsProject>(target); // Required for the iamge list loader
            ImportSexyScriptProject(conf,target);
            conf.Defines.Add("ROCOCO_WINDOWS_API=__declspec(dllexport)");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoGRGDIProject : RococoProject
    {
        public RococoGRGDIProject() : base("rococo.gr.win32-gdi")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<LibTiffProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.AddPublicDependency<RococoGuiRetainedProject>(target);
            conf.AddPublicDependency<RococoGreatSexProject>(target);
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoGRGDITestProject : RococoProject
    {
        public RococoGRGDITestProject() : base("rococo.gr.win32-gdi.test")
        {
            
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoGRGDIProject>(target);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.VcxprojUserFile = new Configuration.VcxprojUserFileSettings();
            conf.VcxprojUserFile.LocalDebuggerCommandArguments = "(GreatSex (Sexml !tests/greatsex.test.sexml))";
        }
    }

    [Sharpmake.Compile]
    public class OggProject : Project
    {
        public OggProject()
        {
            AddTargets(new Target(
               Platform.win64,
               DevEnv.vs2026,
               Optimization.Debug | Optimization.Release,
               OutputType.Dll,
               Blob.NoBlob,
               BuildSystem.MSBuild,
               DotNetFramework.v4_8)
           );

            Name = "lib-ogg";
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.Options.Add(Options.Vc.General.DebugInformation.ProgramDatabase);
            conf.ProjectPath = @"..\..\source\3rd-Party\libogg\win32\VS2022";
            conf.ProjectFileName = "lib-ogg";
            conf.TargetPath = Path.Combine(Roots.RococoRootPath, @"..\..\build\projects\");
            conf.TargetFileName = "lib-ogg";
            conf.Output = Configuration.OutputType.Lib; // Required to create dependencies in a compiled/not-generated object
            conf.SolutionFolder = " - Third-Party Projects";
        }
    }

    [Sharpmake.Compile]
    public class VorbisProject : Project
    {
        public VorbisProject()
        {
            AddTargets(new Target(
               Platform.win64,
               DevEnv.vs2026,
               Optimization.Debug | Optimization.Release,
               OutputType.Dll,
               Blob.NoBlob,
               BuildSystem.MSBuild,
               DotNetFramework.v4_8)
           );

            Name = "lib-vorbis";
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.ProjectPath = @"..\..\source\3rd-Party\libvorbis\win32\VS2022\libvorbis";
            conf.ProjectFileName = "lib-vorbis";
            conf.TargetPath = Path.Combine(Roots.RococoRootPath, @"..\..\build\projects\");
            conf.TargetFileName = "lib-vorbis";
            conf.Output = Configuration.OutputType.Lib; // Required to create dependencies in a compiled/not-generated object
            conf.SolutionFolder = " - Third-Party Projects";
            conf.Options.Add(Options.Vc.General.DebugInformation.ProgramDatabase);
            conf.AddPublicDependency<OggProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class VorbisFileProject : RococoProject
    {
        public VorbisFileProject() : base("lib-vorbis-file")
        {
            AddTargets(new Target(
               Platform.win64,
               DevEnv.vs2026,
               Optimization.Debug | Optimization.Release,
               OutputType.Dll,
               Blob.NoBlob,
               BuildSystem.MSBuild,
               DotNetFramework.v4_8)
           );

            Name = "lib-vorbis-file";

            var src = @"..\..\source\3rd-Party\libvorbis\";
            SetSourcePath(src);
            SourceFilesFilters = new Strings();
            SourceFilesFilters.Add(src + @"lib\vorbisfile.c");
            SourceFilesFilters.Add(src + @"lib\vorbis_malloc.c");
            SourceFilesFilters.Add(src + @"include\vorbis\vorbisfile.h");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.SolutionFolder = " - Third-Party Projects";
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.DependenciesOtherLibraryPaths.Add(Path.Combine(Roots.RococoLibPath, @"[target.Platform]\[conf.Name]\"));
            conf.AddPublicDependency<OggProject>(target);
            conf.AddPublicDependency<VorbisProject>(target);
            conf.Defines.Add("LIBVORBISFILE_EXPORTS");
            conf.IncludePaths.Add(@"..\libogg\include\");
            conf.IncludePaths.Add(@"..\libvorbis\include\");
            conf.Options.Add(Sharpmake.Options.Vc.General.WarningLevel.Level1);
            conf.Options.Add(Options.Vc.General.DebugInformation.ProgramDatabase);
            conf.ModuleDefinitionFile = Path.Combine(SourceRootPath, @"win32\vorbisfile.def");

        }
    }

    [Sharpmake.Generate]
    public class RococoSexyIDEProject : RococoProject
    {
        public RococoSexyIDEProject() : base("rococo.sexy.ide")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);
            conf.Defines.Add("SEXYIDE_API="); 
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyCmdProject : RococoProject
    {
        public RococoSexyCmdProject() : base("rococo.sexy.cmd")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.IncludePaths.Add(Path.Combine(Roots.RococoSexyPath, @"STC\stccore\"));
            conf.AdditionalManifestFiles.Add("rococo.sexy.cmd.manifest");
            conf.AddPublicDependency<RococoSexyIDEProject>(target);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            ImportSexyScriptProject(conf,target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.Defines.Add("SEXYIDE_API=");
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyMathSexProject : RococoProject
    {
        public RococoSexyMathSexProject() : base("rococo.mathsex")
        {
            SourceFiles.Add(@"code-gen\Mathsex.sxh", @"code-gen\config.xc.sexml");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            AddSXHFileBuildStep(conf, target, @"Mathsex.sxh", @"config.xc.sexml", @"rococo\mplat", false, @"code-gen");
        }
    }

    [Sharpmake.Generate]
    public class RococoFontsProject : RococoProject
    {
        public RococoFontsProject() : base("rococo.fonts")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoRALPipelineProject : RococoProject
    {
        public RococoRALPipelineProject() : base("pipeline", @"rococo.RAL\pipeline")
        {
            SourceFiles.Add(@"..\..\include\RAL\RAL.pipeline.h");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.SolutionFolder = "RAL";
            StandardInit(conf, target, Configuration.OutputType.Lib);
        }
    }

    [Sharpmake.Generate]
    public class RococoDX11RendererProject : RococoProject
    {
        public RococoDX11RendererProject() : base("dx11.renderer")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.AddPublicDependency<RococoGraphicsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoFontsProject>(target);
            conf.AddPublicDependency<RococoRALPipelineProject>(target);
            conf.AddPublicDependency<RococoDDSProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoNullRendererProject : RococoProject
    {
        public RococoNullRendererProject() : base("rococo.null.renderer")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoGraphicsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoFontsProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoNullRendererTestProject : RococoProject
    {
        public RococoNullRendererTestProject() : base("rococo.null.renderer.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoNullRendererProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPrivateDependency<RococoMPlatDynamicProject>(target, DependencySetting.OnlyBuildOrder);
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Console);
        }
    }

    [Sharpmake.Generate]
    public class RococoDX11HLSLMonitorProject : RococoProject
    {
        public RococoDX11HLSLMonitorProject() : base("dx11.hlsl.monitor")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoDX11HLSLCompilerProject : RococoProject
    {
        public RococoDX11HLSLCompilerProject() : base("dx11.hlsl.compiler")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoDX11HLSLMonitorProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoFileBrowserProject : RococoProject
    {
        public RococoFileBrowserProject() : base("rococo.file.browser")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);
        }
    }

    [Sharpmake.Generate]
    public class RococoVersioningProject : RococoProject
    {
        public RococoVersioningProject() : base("rococo.version.generator")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.Options.Add(new Sharpmake.Options.Vc.Compiler.DisableSpecificWarnings("4996"));
        }
    }

    [Sharpmake.Generate]
    public class RococoGuiRetainedProject : RococoProject
    {
        public RococoGuiRetainedProject() : base("rococo.gui.retained")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.Defines.Add("ROCOCO_GUI_RETAINED_API=__declspec(dllexport)");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoGuiRetainedCmdLineProject : RococoProject
    {
        public RococoGuiRetainedCmdLineProject() : base("rococo.gr.cmd-line.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.Defines.Add("ROCOCO_GUI_RETAINED_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.AddPublicDependency<RococoGuiRetainedProject>(target);
            conf.AddPublicDependency<LibJPegProject>(target);
            conf.AddPublicDependency<LibTiffProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoGreatSexProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoGreatSexProject : RococoProject
    {
        public RococoGreatSexProject() : base("rococo.great.sex")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.Defines.Add("ROCOCO_GREAT_SEX_API=__declspec(dllexport)");
            conf.AddPublicDependency<RococoGuiRetainedProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoDependencyProject : RococoProject
    {
        public RococoDependencyProject() : base("rococo.dependency", "rococo.dependency")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoGraphicsProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoMPlatProject : RococoProject
    {
        public RococoMPlatProject() : base("rococo.mplat")
        {
            SourceFiles.Add(@"code-gen\Rococo.sxh", @"code-gen\config.xc.sexml");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);

            conf.ExportAdditionalLibrariesEvenForStaticLib = false;
            conf.SourceFilesBuildExcludeRegex.Add(@"mplat.component.template.cpp");
            conf.SourceFilesBuildExcludeRegex.Add(@"mplat.component.template.h");
            conf.SourceFilesBuildExcludeRegex.Add(@"mplat.test.app.cpp");
            conf.AddPublicDependency<RococoDependencyProject>(target);
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.Defines.Add("SEXYIDE_API=");
            AddSXHFileBuildStep(conf, target, @"Rococo.sxh", @"config.xc.sexml", @"rococo\mplat", false, @"code-gen");
        }
    }

    [Sharpmake.Generate]
    public class RococoMPlatDynamicProject : RococoProject
    {
        public RococoMPlatDynamicProject() : base("rococo.mplat.dynamic")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoFontsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoSexyIDEProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.AddPublicDependency<RococoFileBrowserProject>(target);
            conf.AddPublicDependency<RococoGuiRetainedProject>(target);
            conf.AddPrivateDependency<RococoComponentsAnimationProject>(target);
            conf.AddPrivateDependency<RococoComponentsBodyProject>(target);
            conf.AddPrivateDependency<RococoComponentsConfigurationProject>(target);
            conf.AddPrivateDependency<RococoComponentsSkeletonProject>(target);
            conf.AddPrivateDependency<RococoSEXMLProject>(target);
            conf.AddPrivateDependency<RococoAudioProject>(target);
            conf.AddPrivateDependency<RococoApparelRenderingProject>(target); // Publishes the Sexy natives of the doll dresser component, see include/components/interop.inl
            conf.AddPublicDependency<RococoMPlatProject>(target);
            conf.AddPublicDependency<RococoDollsProject>(target);
            conf.AddPublicDependency<RococoDX11RendererProject>(target);
            conf.AddPrivateDependency<RococoNullRendererProject>(target, DependencySetting.OnlyBuildOrder); // Loaded with LoadLibrary when -null-renderer is given, so it is not linked
            conf.Defines.Add("ROCOCO_DOLLS_API=__declspec(dllimport)");
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.Defines.Add("SEXYIDE_API=");
        }
    }

    [Sharpmake.Generate]
    public class RococoMHostProject : RococoProject
    {
        public RococoMHostProject() : base("rococo.mhost")
        {
            SourceFiles.Add(@"code-gen\mhost.sxh", @"code-gen\config.xc.sexml");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoGuiRetainedProject>(target);
            conf.AddPrivateDependency<RococoSEXMLProject>(target);
            conf.AddPrivateDependency<RococoGreatSexProject>(target);
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.Options.Add(Options.Vc.Linker.SubSystem.Windows);

            conf.VcxprojUserFile = new Configuration.VcxprojUserFileSettings
            {
                LocalDebuggerCommandArguments = @"-assets:$(SolutionDir)..\..\assets-cooked\",
                LocalDebuggerWorkingDirectory = @"[conf.TargetPath]"
            };

            // The third item is relative to the interop directory, which is $(ROCOCO_ROOT)content\scripts\interop\
            // We go back 2 directories which takes us to the content root, which is what mhost is set up for
            AddSXHFileBuildStep(conf, target, @"mhost.sxh", @"config.xc.sexml", @"..\..\", false, @"code-gen");
        }
    }

    // A locomotion workbench, an MPLAT app as Hyperverse is: a doll running on a track in slow motion or at any speed, with a GR overlay. Set up in C++ with no scripts, configured by content\animatrix\*.sexml
    [Sharpmake.Generate]
    public class RococoAnimatrixProject : RococoProject
    {
        public RococoAnimatrixProject() : base("rococo.animatrix")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoGuiRetainedProject>(target);
            conf.AddPrivateDependency<RococoSEXMLProject>(target);
            conf.AddPrivateDependency<RococoComponentsSkeletonProject>(target);
            conf.AddPrivateDependency<RococoDollsProject>(target);
            conf.AddPrivateDependency<RococoFaceProject>(target);
            conf.AddPrivateDependency<RococoTailorProject>(target);
            conf.AddPrivateDependency<RococoApparelProject>(target);
            conf.AddPrivateDependency<RococoApparelRenderingProject>(target);
            conf.Defines.Add("ROCOCO_FACE_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_APPAREL_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_APPAREL_RENDERING_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TAILOR_API=__declspec(dllimport)");
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.Options.Add(Options.Vc.Linker.SubSystem.Windows);

            conf.VcxprojUserFile = new Configuration.VcxprojUserFileSettings
            {
                LocalDebuggerCommandArguments = @"-assets:$(SolutionDir)..\..\assets-cooked\",
                LocalDebuggerWorkingDirectory = @"[conf.TargetPath]"
            };
        }
    }

    [Sharpmake.Generate]
    public class RococoSEXMLProject : RococoProject
    {
        public RococoSEXMLProject() : base("rococo.sexml")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll, 17, true, true, false);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.Defines.Add("ROCOCO_SEXML_API=__declspec(dllexport)");
        }
    }

    [Sharpmake.Generate]
    public class DommeProject : RococoProject
    {
        public DommeProject() : base("sexy.domme")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            ImportSexyScriptProject(conf,target);
        }
    }

    [Sharpmake.Generate]
    public class DommeTestProject : RococoProject
    {
        public DommeTestProject() : base("sexy.domme.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<DommeProject>(target);
            ImportSexyScriptProject(conf,target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Console);
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyStudioLibProject : RococoProject
    {
        public RococoSexyStudioLibProject() : base("sexystudio-lib")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoSexInferenceProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            conf.SolutionFolder = " - SexyStudio";
            conf.Defines.Add("SEXYSTUDIO_API=__declspec(dllexport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyStudioProject : RococoProject
    {
        public RococoSexyStudioProject() : base("sexystudio")
        {
            SourceFiles.Add("sexystudio.rc");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoSexyStudioLibProject>(target);
            conf.AddPublicDependency<RococoSexInferenceProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            // No sexy.script: SexyStudio parses with sexy.s-parser and infers types itself. It calls nothing in sexy.script
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.SolutionFolder = " - SexyStudio";
            conf.Defines.Add("SEXYSTUDIO_API=__declspec(dllimport)");
        }
    }

    public static class SolutionFolders
    {
        public static string CFGS
        {
            get
            {
                return " - Control-Flow Graph System";
            }
        }
    }

    // This app hosts abstract MVC objects implemented as DLLs and links them together. It assumes very little about what is being hosted
    [Sharpmake.Generate]
    public class RococoModuleHostApp : RococoProject
    {
        public RococoModuleHostApp() : base("rococo.modulehost.app")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.SolutionFolder = SolutionFolders.CFGS;
            conf.VcxprojUserFile = new Configuration.VcxprojUserFileSettings();

            // Annoyingly Sharpmake replaced the outdir directive, rather than letting Visual studio handle it as a macro. Too busy to fix this  - TODO - fix this.
            conf.VcxprojUserFile.LocalDebuggerCommandArguments = "-controller:$(OutDirFullPath)cfgs.host.dll -view:$(OutDirFullPath)rococo.abstract.editor.dll";
        }
    }

    // An MVC view object that provides a property sheet, toolbar, context menu and flat space for editing. On Windows used basic HWND mechanics to provide editing
    [Sharpmake.Generate]
    public class RococoAbstractEditor : RococoProject
    {
        public RococoAbstractEditor() : base("rococo.abstract.editor")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            conf.SolutionFolder = SolutionFolders.CFGS;
        }
    }

    // A controller/marshaller that populates the abstract editor with control-flow graph widgets
    [Sharpmake.Generate]
    public class CFGSFlatEditorMarshaller : RococoProject
    {
        public CFGSFlatEditorMarshaller() : base("cfgs.editor.marshaller", "cfgs/cfgs.editor.marshaller")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            conf.SolutionFolder = SolutionFolders.CFGS;
            conf.Defines.Add("CFGS_MARSHALLER_API=__declspec(dllexport)");
        }
    }

    // A controller/marshaller that populates the abstract editor with control-flow graph widgets
    [Sharpmake.Generate]
    public class CFGSSexyIDE : RococoProject
    {
        public CFGSSexyIDE() : base("cfgs.sexy.ide", "cfgs/cfgs.sexy.ide")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.AddPublicDependency<CFGSFlatEditorMarshaller>(target);
            conf.AddPublicDependency<CFGSHostModule>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            conf.SolutionFolder = SolutionFolders.CFGS;
            conf.Defines.Add("CFGS_CONTEXT_POPUP_API=__declspec(dllexport)");
            conf.Defines.Add("SEXYSTUDIO_API=__declspec(dllimport)");
        }
    }

    // A controller/marshaller that populates the abstract editor with control-flow graph widgets
    [Sharpmake.Generate]
    public class CFGSSexyCLI : RococoProject
    {
        public CFGSSexyCLI() : base("cfgs.sexy.cli", "cfgs/cfgs.sexy.cli")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Console);
            conf.SolutionFolder = SolutionFolders.CFGS;
        }
    }

    // A controller/marshaller that populates the abstract editor with control-flow graph widgets
    [Sharpmake.Generate]
    public class CFGSHostModule : RococoProject
    {
        public CFGSHostModule() : base("cfgs.host", "cfgs/cfgs.host")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<CFGSFlatEditorMarshaller>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            conf.SolutionFolder = SolutionFolders.CFGS;
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyStudioAppProject : RococoProject
    {
        public RococoSexyStudioAppProject() : base("sexystudio.app")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoSexyStudioProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
            conf.SolutionFolder = " - SexyStudio";
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyStudioTestProject : RococoProject
    {
        public RococoSexyStudioTestProject() : base("sexystudio.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            // The headless tests link the GUI-free sexystudio-lib. The IDE tests load sexystudio.dll at run time, as Notepad++ does, so it is built first but not linked
            conf.AddPublicDependency<RococoSexyStudioLibProject>(target);
            conf.AddPrivateDependency<RococoSexyStudioProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.AddPublicDependency<RococoSexInferenceProject>(target);
            conf.SolutionFolder = " - SexyStudio";
            conf.Defines.Add("SEXYSTUDIO_API=__declspec(dllimport)");
        }
    }

    [Sharpmake.Generate]
    public class RococoSexyStudio4NPPProject : RococoProject
    {
        public RococoSexyStudio4NPPProject() : base("sexystudio.4.NPP")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.Defines.Add("UNICODE");
            conf.Defines.Add("_ITERATOR_DEBUG_LEVEL=0");
            conf.SolutionFolder = " - SexyStudio";

            string cmdLine = string.Format(@"C:\Program Files\Notepad++\notepad++.exe");
            conf.VcxprojUserFile = new Configuration.VcxprojUserFileSettings();
            conf.VcxprojUserFile.LocalDebuggerCommand = cmdLine;
        }
    }

    [Sharpmake.Generate]
    public class RococoAudioProject : RococoProject
    {
        public RococoAudioProject() : base("rococo.audio")
        {
            base.SourceFiles.Add("audio.sxh");
            base.SourceFiles.Add("config.xc.sexml");
            SourceFiles.Add(@"..\include\rococo.audio.h");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.Defines.Add("ROCOCO_AUDIO_API=__declspec(dllexport)");
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoMathsProject>(target);
            conf.AddPublicDependency<VorbisFileProject>(target);
            conf.IncludePaths.Add(@"..\..\3rd-party\libvorbis\include\");
            conf.IncludePaths.Add(@"..\..\3rd-party\libogg\include\");
            AddSXHFileBuildStep(conf, target, "Audio.sxh", "config.xc.sexml", @"rococo\audio", false);
        }
    }

    [Sharpmake.Generate]
    public class RococoDDSProject : RococoProject
    {
        public RococoDDSProject() : base("rococo.dds")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.Defines.Add("ROCOCO_DDS_API=__declspec(dllexport)");
            conf.AddPublicDependency<RococoUtilsProject>(target);
        }
    }

    [Sharpmake.Compile]
    public class RococoBuildFinalProject : Project
    {
        public RococoBuildFinalProject()
        {
            AddTargets(new Target(
               Platform.win64,
               DevEnv.vs2026,
               Optimization.Debug | Optimization.Release,
               OutputType.Dll,
               Blob.NoBlob,
               BuildSystem.MSBuild,
               DotNetFramework.v4_8)
           );

            Name = "rococo.build.final";
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.ProjectPath = @"..\..\build\hand-coded-projects\";
            conf.ProjectFileName = "rococo.build.final";

            conf.TargetPath = Path.Combine(Roots.RococoRootPath, @"..\..\build\projects\");
            conf.TargetFileName = "rococo.build.final.vcxproj";

            conf.Output = Configuration.OutputType.None; // Required to create dependencies in a compiled/not-generated object

            conf.AddPrivateDependency<RococoPackagerProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoHashUpdaterProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoDollsProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoAudioProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoMPlatProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoMHostProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<SexyBennyHillProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoSexyStudioTestProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoSexyStudio4NPPProject>(target, DependencySetting.OnlyBuildOrder);
        }
    }

    [Sharpmake.Compile]
    public class RococoBuildFinalFastProject : Project
    {
        public RococoBuildFinalFastProject()
        {
            AddTargets(new Target(
               Platform.win64,
               DevEnv.vs2026,
               Optimization.Debug | Optimization.Release,
               OutputType.Dll,
               Blob.NoBlob,
               BuildSystem.MSBuild,
               DotNetFramework.v4_8)
           );

            Name = "rococo.build.final.fast";
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.ProjectPath = @"..\..\build\hand-coded-projects\";
            conf.ProjectFileName = "rococo.build.final.fast";

            conf.TargetPath = Path.Combine(Roots.RococoRootPath, @"..\..\build\projects\");
            conf.TargetFileName = "rococo.build.final.fast.vcxproj";

            conf.Output = Configuration.OutputType.None; // Required to create dependencies in a compiled/not-generated object

            conf.AddPrivateDependency<RococoDollsProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoPackagerProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoHashUpdaterProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoAudioProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoMPlatProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<RococoMHostProject>(target, DependencySetting.OnlyBuildOrder);
            conf.AddPrivateDependency<SexyBennyHillProject>(target, DependencySetting.OnlyBuildOrder);
        }
    }


    [Sharpmake.Generate]
    public class RococoAudioTestProject : RococoProject
    {
        public RococoAudioTestProject() : base("rococo.audio.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.AddPublicDependency<RococoAudioProject>(target);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<RococoWindowsProject>(target);
            conf.Options.Add(Sharpmake.Options.Vc.Linker.SubSystem.Windows);
        }
    }

    [Sharpmake.Generate]
    public class SexyUtilProject : SexyProject
    {
        public SexyUtilProject() : base("sexy.util", "Utilities")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll, 17, true, false);
            conf.Defines.Add("SEXYUTIL_API=__declspec(dllexport)");
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.SolutionFolder = " - Sexy";
            conf.IncludePaths.Add(System.IO.Path.Join(Roots.RococoSexyPath, "STC", "stccore"));
        }
    }

    [Sharpmake.Generate]
    public class SexyDotNetCLIProject : SexyProject
    {
        public SexyDotNetCLIProject() : base("sexy.dotnet.cli", "sexy.dotnet.cli")
        {

        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.DotNetClassLibrary);
            conf.SolutionFolder = " - Sexy";
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<SexyVMProject>(target);
            conf.AddPublicDependency<SexyCompilerProject>(target);
            ImportSexyScriptProject(conf,target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.Options.Add(Options.Vc.General.CommonLanguageRuntimeSupport.ClrSupport);
            conf.Options.Add(Options.Vc.Compiler.Exceptions.EnableWithSEH);
            conf.Options.Add(Options.Vc.Compiler.RTTI.Enable);
        }
    }

    [Sharpmake.Generate]
    public class SexyDotNetIDEProject : SexyCSharpProject
    {
        public SexyDotNetIDEProject() : base("sexy.dotnet.ide", "sexy.dotnet.ide", Platform.win64)
        {
            StartupObject = "SexyDotNet.Program";
        }

        [Configure()]
        public override void ConfigureAll(Configuration conf, Target target)
        {
            conf.SolutionFolder = " - Sexy";
            conf.AddPublicDependency<SexyDotNetCLIProject>(target);
            conf.Output = Configuration.OutputType.DotNetWindowsApp;
            conf.Options.Add(Options.CSharp.AllowUnsafeBlocks.Enabled);
            base.ConfigureAll(conf, target);
            conf.TargetLibraryPath = Path.Combine(Roots.RococoLibPath, @"[target.Platform]\[conf.Name]\");
            if (target.Optimization == Optimization.Debug)
            {
                conf.Options.Add(Options.Vc.Compiler.RuntimeLibrary.MultiThreadedDebugDLL);
            }
            else
            {
                conf.Options.Add(Options.Vc.Compiler.RuntimeLibrary.MultiThreadedDLL);
            }

            conf.ReferencesByName.Add(
                "System",
                "System.Xaml",
                "System.Xml",
                "WindowsBase",
                "PresentationCore",
                "PresentationFramework"
            );

        }
    }

    [Sharpmake.Generate]
    public class SexyBennyHillProject : SexyProject
    {
        public SexyBennyHillProject() : base("sexy.bennyhill", "sexy.bennyhill")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            conf.Defines.Add("SEXYUTIL_API=__declspec(dllexport)");
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<RococoSEXMLProject>(target); // reads config files (*.xc.sexml), see bennyhill.config.sexml.inl
            conf.Options.Add(new Sharpmake.Options.Vc.Compiler.DisableSpecificWarnings("4100", "4189"));
            conf.SolutionFolder = " - Sexy";
        }
    }

    [Sharpmake.Generate]
    public class SexyVMProject : SexyProject
    {
        public SexyVMProject() : base("sexy.vm", "SVM/svmcore")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.SolutionFolder = " - Sexy";
        }
    }

    [Sharpmake.Generate]
    public class SexyCompilerProject : SexyProject
    {
        public SexyCompilerProject() : base("sexy.compiler", "STC/stccore")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);
            conf.Defines.Add("SEXYCOMPILER_API=__declspec(dllexport)");
            conf.SolutionFolder = " - Sexy";
        }
    }

    [Sharpmake.Generate]
    public class SexySParserProject : SexyProject
    {
        public SexySParserProject() : base("sexy.s-parser", "SP/sexy.s-parser")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Lib);
            conf.SolutionFolder = " - Sexy";
        }
    }

    [Sharpmake.Generate]
    public class SexyScriptTestProject : SexyProject
    {
        public SexyScriptTestProject() : base("sexy.script.test", "SS/sexy.script.test")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Exe);
            ImportSexyScriptProject(conf,target);
            conf.AddPublicDependency<SexyCompilerProject>(target);
            conf.AddPublicDependency<SexyCoroutinesProject>(target);
            conf.AddPublicDependency<SexyReflectionProject>(target);
            conf.AddPublicDependency<SexyMathsProject>(target);
            conf.SolutionFolder = " - Sexy";
        }
    }

    [Sharpmake.Generate]
    public class SexyCoroutinesProject : SexyProject
    {
        public SexyCoroutinesProject() : base("sexy.nativelib.coroutines", "SS/sexy.nativelib.coroutines")
        {
            SourceFiles.Add("coroutines.sxh");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.SolutionFolder = " - Sexy";

            // We dont need the sxy file, as a copy is embedded in Sys.Types.sxy. So dump to the temp folder
            AddSXHFileBuildStep(conf, target, "coroutines.sxh", "config.xc.sexml", @"..\..\..\gen\temp", false);
        }
    }

    [Sharpmake.Generate]
    public class SexyReflectionProject : SexyProject
    {
        public SexyReflectionProject() : base("sexy.nativelib.reflection", "SS/sexy.nativelib.reflection")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            ImportSexyScriptProject(conf,target);
            conf.SolutionFolder = " - Sexy";
        }
    }

    [Sharpmake.Generate]
    public class SexyMathsProject : SexyProject
    {
        public SexyMathsProject() : base("sexy.nativelib.maths", "SS/sexy.nativelib.maths")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<RococoUtilsProject>(target);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.SolutionFolder = " - Sexy";
        }
    }

    [Sharpmake.Generate]
    public class SexyIncludeProject : RococoProject
    {
        public SexyIncludeProject() : base("sexy.include", "sexy/Common")
        {
            SourceFilesExtensions.Add(".h");
            SourceFilesExtensions.Add(".inl");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Utility);
            conf.SolutionFolder = " - Global Headers";
        }
    }

    [Sharpmake.Generate]
    public class SexyScriptProject : SexyProject
    {
        public SexyScriptProject() : base("sexy.script", "SS/sexy.script")
        {
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<SexyUtilProject>(target);
            conf.AddPublicDependency<SexyCompilerProject>(target);
            conf.AddPublicDependency<SexyVMProject>(target);
            conf.AddPublicDependency<SexySParserProject>(target);
            conf.Options.Add(new Sharpmake.Options.Vc.Compiler.DisableSpecificWarnings("4100", "4189", "4244"));
            conf.Defines.Add("SCRIPTEXPORT_API=__declspec(dllexport)");
            conf.Defines.Add("SEXYIDE_API=");
            conf.SolutionFolder = " - Sexy";

            string flags = "/i  /y  /d  /q";
            string source = "$(SolutionDir)..\\source\\rococo\\sexy\\NativeSource\\*.sxy";
            string destination = "$(SolutionDir)..\\content\\scripts\\native";

            conf.EventPostBuild.Add("xcopy " + source + " " + destination + " " + flags);
        }
    }

    [Sharpmake.Generate]
    public class LibTiffProject : ThirdPartyProject
    {
        public LibTiffProject() : base("lib-tiff", @"libtiff\libtiff\")
        {
            Exclude("tif_win32.c", "tif_unix.c");
            SourceFiles.Add(Path.Combine(SourceRootPath, "..", "tiff.readimage.cpp"));
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.AddPublicDependency<LibJPegProject>(target);
            conf.AddPublicDependency<LibZipProject>(target);
            conf.IncludePaths.Add(Path.Combine(Roots.ThirdPartyPath, "libjpg", "jpeg-6b"));
            conf.IncludePaths.Add(Path.Combine(Roots.ThirdPartyPath, @"zlib"));
            conf.IncludePaths.Add(Path.Combine(SourceRootPath));
            conf.IncludePaths.Add(Roots.RococoIncludePath);
            conf.Options.Add(new Sharpmake.Options.Vc.Compiler.DisableSpecificWarnings("4100", "4244", "4267", "4996", "4456", "4334", "4706", "4133", "4457", "4311", "4324"));
            conf.Defines.Add("_ROCOCO_WIDECHAR_=wchar_t");
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllimport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllexport)");
            conf.Defines.Add("LIBTIFF_IMPLEMENTS_OWN_ROCOCO_OS=1");
            AddDefaultLibraries(conf);
        }
    }

    [Sharpmake.Generate]
    public class LibZipProject : ThirdPartyProject
    {
        public LibZipProject() : base("lib-zip", @"zlib")
        {
            //Exclude();
            SourceFilesExcludeRegex.Add(@".*contrib\.*");
            SourceFilesExcludeRegex.Add(@".*examples\.*");
            SourceFilesExcludeRegex.Add(@".*test\.*");
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.IncludePaths.Add(Roots.RococoIncludePath);
            conf.Options.Add(new Sharpmake.Options.Vc.Compiler.DisableSpecificWarnings("4131", "4324", "4244", "4127", "4996"));
            AddDefaultLibraries(conf);
            conf.Defines.Add("ZLIB_DLL");
        }
    }

    [Sharpmake.Generate]
    public class LibJPegProject : ThirdPartyProject
    {
        public LibJPegProject() : base("lib-jpg", @"libjpg\jpeg-6b\")
        {
            Exclude("ansi2knr.c", "example.c", "ckConfig.c", "cjpeg.c", "djpeg.c", "jmemmac.c", "jmemdos.c", "jmemname.c");
            Exclude("rdjpgcom.c", "wrjpgcom.c", "jpegtran.c", "wrjpgcom.c", "jmemansi.c", "jpegtran.c");
            SourceFiles.Add(Path.Combine(SourceRootPath, @"..\jpg.readimage.cpp"));
            SourceFiles.Add(Path.Combine(SourceRootPath, @"..\jpg.writeimage.cpp"));
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            StandardInit(conf, target, Configuration.OutputType.Dll);
            conf.IncludePaths.Add(Path.Combine(Roots.ThirdPartyPath, @"libjpg\jpeg-6b\"));
            conf.IncludePaths.Add(Roots.RococoIncludePath);
            conf.IncludePaths.Add(Path.Combine(Roots.ThirdPartyPath, @"zlib"));
            conf.Defines.Add("ROCOCO_JPEG_API=__declspec(dllexport)");
            conf.Defines.Add("ROCOCO_TIFF_API=__declspec(dllimport)");
            conf.Defines.Add("_ROCOCO_WIDECHAR_=wchar_t");
            conf.Defines.Add("LIBJPG_IMPLEMENTS_OWN_ROCOCO_OS=1");
            conf.Options.Add(new Sharpmake.Options.Vc.Compiler.DisableSpecificWarnings("4996", "4100", "4324", "4146", "4244", "4267", "4127", "4702", "4611"));
        }
    }

    public static class SolutionBuilder
    {
        public static void AddSexySuite(Solution.Configuration conf, Target target)
        {
            conf.AddProject<SexyVMProject>(target);
            conf.AddProject<SexyCompilerProject>(target);
            conf.AddProject<SexyScriptProject>(target);
            conf.AddProject<SexySParserProject>(target);
            conf.AddProject<SexyScriptTestProject>(target);
            conf.AddProject<SexyCoroutinesProject>(target);
            conf.AddProject<SexyReflectionProject>(target);
            conf.AddProject<SexyMathsProject>(target);
            conf.AddProject<SexyBennyHillProject>(target);
            conf.AddProject<SexyIncludeProject>(target);
            conf.AddProject<DommeProject>(target);
            conf.AddProject<DommeTestProject>(target);
        }

        public static void AddThirdPartyLibs(Solution.Configuration conf, Target target)
        {
            conf.AddProject<LibJPegProject>(target);
            conf.AddProject<LibTiffProject>(target);
            conf.AddProject<LibZipProject>(target);
            conf.AddProject<OggProject>(target);
            conf.AddProject<VorbisProject>(target);
            conf.AddProject<VorbisFileProject>(target);
            // conf.AddProject<RococoVorbisFileProject>(target);
        }

        public static void AddRococoMajorLibs(Solution.Configuration conf, Target target)
        {
            conf.AddProject<RococoDDSProject>(target);
            conf.AddProject<RococoECSProject>(target);
            conf.AddProject<RococoComponentsConfigurationProject>(target);
            conf.AddProject<RococoComponentsAnimationProject>(target);
            conf.AddProject<RococoComponentsBodyProject>(target);
            conf.AddProject<RococoComponentsSkeletonProject>(target);
            conf.AddProject<RococoSEXMLProject>(target);
            conf.AddProject<RococoMathsProject>(target);
            conf.AddProject<RococoDollsProject>(target);
            conf.AddProject<RococoDollsTestProject>(target);
            conf.AddProject<RococoFaceProject>(target);
            conf.AddProject<RococoFaceTestProject>(target);
            conf.AddProject<RococoTailorProject>(target);
            conf.AddProject<RococoApparelProject>(target);
            conf.AddProject<RococoApparelRenderingProject>(target);
            conf.AddProject<RococoPackagerProject>(target);
            conf.AddProject<RococoHashUpdaterProject>(target);
            conf.AddProject<RococoWindowsProject>(target);
            conf.AddProject<RococoSexyIDEProject>(target);
            conf.AddProject<RococoSexyCmdProject>(target);
            conf.AddProject<RococoSexyMathSexProject>(target);
            conf.AddProject<RococoFontsProject>(target);
            conf.AddProject<RococoFileBrowserProject>(target);
            conf.AddProject<RococoGuiRetainedProject>(target);
            conf.AddProject<RococoGuiRetainedCmdLineProject>(target);
            conf.AddProject<RococoGreatSexProject>(target);
            conf.AddProject<RococoAudioProject>(target);
            conf.AddProject<RococoAudioTestProject>(target);
            conf.AddProject<RococoECSTestProject>(target);
            conf.AddProject<RococoNullRendererTestProject>(target);
            conf.AddProject<RococoUtilsTestProject>(target);
            conf.AddProject<RococoIncludeProject>(target);
            conf.AddProject<SexyIncludeProject>(target);
            conf.AddProject<RococoGRGDIProject>(target);
            conf.AddProject<RococoGRGDITestProject>(target);
            conf.AddProject<RococoVersioningProject>(target);
            conf.AddProject<RococoGraphicsProject>(target);
            conf.AddProject<RococoSexInferenceProject>(target);
            conf.AddProject<RococoRALPipelineProject>(target);
            conf.AddProject<RococoMPlatProject>(target);
            conf.AddProject<RococoMPlatDynamicProject>(target);
            conf.AddProject<RococoNullRendererProject>(target);
            conf.AddProject<RococoMHostProject>(target);
            conf.AddProject<RococoAnimatrixProject>(target);
            conf.AddProject<RococoMathsTestProject>(target);
        }

        public static void AddUE5ibs(Solution.Configuration conf, Target target)
        {
            conf.AddProject<RococoSexyGen4UnrealProject>(target);
            conf.AddProject<SexyUE5APILib>(target, inactiveProject: true);
        }

        public static void AddSexyStudio(Solution.Configuration conf, Target target)
        {
            conf.AddProject<RococoSexyStudioProject>(target);
            conf.AddProject<RococoSexyStudioAppProject>(target);
            conf.AddProject<RococoSexyStudioTestProject>(target);
            conf.AddProject<RococoSexyStudio4NPPProject>(target);
            conf.AddProject<RococoSexyStudioLibProject>(target);
        }

        public static void AddControlFlowGraphStudio(Solution.Configuration conf, Target target)
        {
            conf.AddProject<RococoModuleHostApp>(target);
            conf.AddProject<RococoAbstractEditor>(target);
            conf.AddProject<CFGSFlatEditorMarshaller>(target);
            conf.AddProject<CFGSSexyIDE>(target);
            conf.AddProject<CFGSSexyCLI>(target);
            conf.AddProject<CFGSHostModule>(target);
        }
    }

    [Sharpmake.Generate]
    public class RococoCSharpSolution : Solution
    {
        public RococoCSharpSolution()
        {
            Name = "rococo.sharpmake";

            AddTargets(new Target(
                Platform.win64,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );

            //	MergePlatformConfiguration = true;
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.SolutionFileName = "rococo.all";
            conf.SolutionPath = Path.Combine(base.SharpmakeCsPath, @"..\");

            conf.AddProject<RococoUtilsProject>(target);

            SolutionBuilder.AddRococoMajorLibs(conf, target);
            SolutionBuilder.AddSexySuite(conf, target);
            SolutionBuilder.AddThirdPartyLibs(conf, target);
            SolutionBuilder.AddSexyStudio(conf, target);
            SolutionBuilder.AddControlFlowGraphStudio(conf, target);
            //SolutionBuilder.AddUE5ibs(conf, target);
            conf.AddProject<RococoDX11HLSLCompilerProject>(target);
            conf.AddProject<RococoDX11HLSLMonitorProject>(target);
            conf.AddProject<RococoBuildFinalProject>(target);

            //conf.AddProject<SexyDotNetIDEProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class FastDevSolution : Solution
    {
        public FastDevSolution()
        {
            Name = "rococo.sharpmake";

            AddTargets(new Target(
                Platform.win64,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );

            //	MergePlatformConfiguration = true;
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.SolutionFileName = "rococo.fastdev";
            conf.SolutionPath = Path.Combine(base.SharpmakeCsPath, @"..\");

            conf.AddProject<RococoUtilsProject>(target);

            SolutionBuilder.AddRococoMajorLibs(conf, target);
            SolutionBuilder.AddSexySuite(conf, target);
            SolutionBuilder.AddThirdPartyLibs(conf, target);
            conf.AddProject<RococoBuildFinalFastProject>(target);
            conf.AddProject<RococoDX11HLSLCompilerProject>(target);
            conf.AddProject<RococoDX11HLSLMonitorProject>(target);
        }
    }

    [Sharpmake.Generate]
    public class ThirdPartySolution : Solution
    {
        public ThirdPartySolution()
        {
            Name = "rococo.3rd-party";

            AddTargets(new Target(
                Platform.win64,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );

            //	MergePlatformConfiguration = true;
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.SolutionFileName = "rococo.3rd-party";
            conf.SolutionPath = Path.Combine(base.SharpmakeCsPath, @"..\");

            SolutionBuilder.AddThirdPartyLibs(conf, target);
        }
    }

    [Sharpmake.Generate]
    public class SexySolution : Solution
    {
        public SexySolution()
        {
            Name = "sexy.all";

            AddTargets(new Target(
                Platform.win64,
                DevEnv.vs2026,
                Optimization.Debug | Optimization.Release,
                OutputType.Dll,
                Blob.NoBlob,
                BuildSystem.MSBuild,
                DotNetFramework.v4_8)
            );
        }

        [Configure()]
        public void ConfigureAll(Configuration conf, Target target)
        {
            conf.SolutionFileName = "sexy.all";
            conf.SolutionPath = Path.Combine(base.SharpmakeCsPath, @"..\");

            conf.AddProject<RococoUtilsProject>(target);
            SolutionBuilder.AddSexySuite(conf, target);
            conf.AddProject<RococoIncludeProject>(target);
        }
    }

    public static class Main
    {
        [Sharpmake.Main]
        public static void SharpmakeMain(Sharpmake.Arguments arguments)
        {
            goto skip;
        skip:
            arguments.Generate<RococoCSharpSolution>();
            arguments.Generate<SexySolution>();
            arguments.Generate<FastDevSolution>();
            arguments.Generate<ThirdPartySolution>();

            arguments.Generate<RococoUtilsProject>();
            arguments.Generate<SexyUtilProject>();

            arguments.Generate<SexyVMProject>();
            arguments.Generate<SexyCompilerProject>();
            arguments.Generate<SexyScriptProject>();
            arguments.Generate<SexySParserProject>();
            arguments.Generate<SexyScriptTestProject>();
            arguments.Generate<SexyCoroutinesProject>();
            arguments.Generate<SexyReflectionProject>();
            arguments.Generate<SexyMathsProject>();
            arguments.Generate<SexyBennyHillProject>();

            arguments.Generate<LibJPegProject>();
            arguments.Generate<LibTiffProject>();
            arguments.Generate<LibZipProject>();

            arguments.Generate<RococoDDSProject>();

            arguments.Generate<RococoECSProject>();
            arguments.Generate<RococoComponentsAnimationProject>();
            arguments.Generate<RococoComponentsConfigurationProject>();
            arguments.Generate<RococoComponentsBodyProject>();
            arguments.Generate<RococoComponentsSkeletonProject>();

            arguments.Generate<RococoMathsProject>();
            arguments.Generate<RococoMathsTestProject>();
            arguments.Generate<RococoDollsProject>();
            arguments.Generate<RococoDollsTestProject>();
            arguments.Generate<RococoFaceProject>();
            arguments.Generate<RococoFaceTestProject>();
            arguments.Generate<RococoTailorProject>();
            arguments.Generate<RococoApparelProject>();
            arguments.Generate<RococoApparelRenderingProject>();
            arguments.Generate<RococoPackagerProject>();
            arguments.Generate<RococoHashUpdaterProject>();
            arguments.Generate<RococoWindowsProject>();
            arguments.Generate<RococoSexyIDEProject>();
            arguments.Generate<RococoSexyCmdProject>();
            arguments.Generate<RococoSexyMathSexProject>();
            arguments.Generate<RococoFontsProject>();
            arguments.Generate<RococoDX11RendererProject>();
            arguments.Generate<RococoNullRendererProject>();
            arguments.Generate<RococoNullRendererTestProject>();
            arguments.Generate<RococoFileBrowserProject>();
            arguments.Generate<RococoGuiRetainedProject>();
            arguments.Generate<RococoGuiRetainedCmdLineProject>();

            arguments.Generate<RococoMPlatProject>();
            arguments.Generate<RococoMPlatDynamicProject>();
            arguments.Generate<RococoMHostProject>();
            arguments.Generate<RococoAnimatrixProject>();
            arguments.Generate<RococoSexyStudioLibProject>();
            arguments.Generate<RococoSexyStudioProject>();
            arguments.Generate<RococoSexyStudioAppProject>();
            arguments.Generate<RococoSexyStudioTestProject>();
            arguments.Generate<RococoAudioProject>();
            arguments.Generate<RococoAudioTestProject>();
            arguments.Generate<RococoBuildFinalProject>();
            arguments.Generate<RococoBuildFinalFastProject>();
            arguments.Generate<RococoSexyStudio4NPPProject>();

            arguments.Generate<RococoECSTestProject>();
            arguments.Generate<RococoUtilsTestProject>();
            arguments.Generate<SexyDotNetCLIProject>();
            //arguments.Generate<SexyDotNetIDEProject>();
            arguments.Generate<RococoIncludeProject>();
            arguments.Generate<RococoGRGDIProject>();
            arguments.Generate<RococoGRGDITestProject>();

            arguments.Generate<SexyIncludeProject>();
            arguments.Generate<OggProject>();
            arguments.Generate<VorbisProject>();
            arguments.Generate<VorbisFileProject>();

            arguments.Generate<RococoVersioningProject>();

            arguments.Generate<RococoSEXMLProject>();
            arguments.Generate<RococoGraphicsProject>();
            arguments.Generate<RococoSexInferenceProject>();

            arguments.Generate<RococoDX11HLSLMonitorProject>();
            arguments.Generate<RococoDX11HLSLCompilerProject>();

            arguments.Generate<RococoRALPipelineProject>();

            arguments.Generate<DommeProject>();
            arguments.Generate<DommeTestProject>();

            arguments.Generate<RococoSexyGen4UnrealProject>();

        //    arguments.Generate<SexyUE5APILib>();
        }
    }
}