#include <rococo.renderer.h>
#include <rococo.mplat.h>
#include <rococo.sexy.ide.h>
#include <rococo.strings.h>

#include <sexy.script.h>

#include <vector>
#include <algorithm>
#include <string>

#include <rococo.asset.generator.h>
#include <rococo.csv.h>

using namespace Rococo;
using namespace Rococo::IO;
using namespace Rococo::Assets;
using namespace Rococo::Events;
using namespace Rococo::Sexy;

struct TestApp : IApp, private IScene, public IEventCallback<FileModifiedArgs>
{
   Platform& platform;
   AutoFree<IAssetGenerator> assetGenerator;

   TestApp(Platform& _platform): platform(_platform)
   {
      assetGenerator = Rococo::Assets::CreateAssetGenerator_SexyContentFile(platform.installation);
   }

   void Free() override
   {
      delete this;
   }

   RGBA GetClearColour() const override
   {
      return RGBA(0.0f, 0.0f, 0.0f, 1.0f);
   }

   const Light* GetLights(uint32& nLights) const override
   {
	   nLights = 0;
	   return nullptr;
   }

   void OnGuiResize(Vec2i span) override
   {
	   UNUSED(span);
   }

   void RenderGui(IGuiRenderContext& grc) override
   {
      platform.gui.RenderLog(grc);
   }

   void GetCamera(Matrix4x4& camera, Matrix4x4& world, Matrix4x4& proj, Vec4& eye, Vec4& viewDir)
   {
	   proj = camera = world = Matrix4x4::Identity();
	   eye = { 0,0,0 };
	   viewDir = { 0,0,1 };
   }

   void RenderObjects(IRenderContext& rc, bool skinned) override
   {
         
   }

   void RenderShadowPass(const DepthRenderData& drd, IRenderContext& rc, bool skinned) override
   {

   }

   void OnEvent(FileModifiedArgs& args) override
   {
      U8FilePath pingPath;
	  platform.installation.ConvertSysPathToPingPath(args.sysPath, pingPath);
      platform.utilities.RefreshResource(pingPath);
   }

   uint32 OnFrameUpdated(const IUltraClock& clock) override
   {
      platform.os.EnumerateModifiedFiles(*this);
      platform.publisher.Deliver();
      platform.renderer.Render(Graphics::ENVIRONMENTAL_MAP_FIXED_CUBE, *this);
      
      return 2; // 2 millisecond sleep period
   }

   void OnKeyboardEvent(const KeyboardEvent& k) override
   {

   }

   void OnMouseEvent(const MouseEvent& me) override
   {
      UNUSED(me);
   }

   void OnCreate() override
   {
	   struct LinkAssetGeneratorCallback : IEventCallback<ScriptCompileArgs>
	   {
		   LinkAssetGeneratorCallback(IAssetGenerator& _generator, IInstallation& _installation) :
			   generator(_generator), installation(_installation)
		   {

		   }

           IInstallation& installation;
		   IAssetGenerator& generator;

		   void OnEvent(ScriptCompileArgs& args)
		   {
			   LinkAssetGenerator(generator, args.ss);
               LinkAssetLoader(installation, args.ss);
		   }
       } addArchiver(*assetGenerator, platform.installation);
       platform.utilities.RunEnvironmentScript(addArchiver, "!scripts/test.app.created.sxy", true);
   }

   ID_CUBE_TEXTURE GetSkyboxCubeId() const
   {
	   return ID_CUBE_TEXTURE::Invalid();
   }
};

namespace Test
{
   IApp* CreateApp(Platform& platform)
   {
      return new TestApp(platform);
   }
}