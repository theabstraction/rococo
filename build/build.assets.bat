cd /d %~dp0
dotnet run --project asset-cooker/AssetCooker.csproj
xcopy ..\..\assets\textures\hv\materials\hi-rez\*.sexml ..\..\assets-cooked\textures\hv\materials\hi-rez\*.sexml /Y /I
xcopy ..\..\assets\textures\hv\materials\hi-rez\default_n.dds  ..\..\assets-cooked\textures\hv\materials\hi-rez\ /Y /I
rem Models are not cooked, but HV reads the first person body's doll from the cooked assets as !models/MarySue.doll.s. The assets repo calls the file BP_MHA_MarySue.doll.s
if not exist ..\..\assets-cooked\models mkdir ..\..\assets-cooked\models
copy /Y ..\..\assets\models\BP_MHA_MarySue.doll.s ..\..\assets-cooked\models\MarySue.doll.s


