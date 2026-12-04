
import java.io.*;import java.util.*;
class Vec3D {double yCoord;static Vec3D createVector(double x,double y,double z){Vec3D v=new Vec3D();v.yCoord=y;return v;}}
class Player {double prevPosX,prevPosY,prevPosZ,posX,posY,posZ; 
	public Vec3D getPosition(float var1) {
		if(var1 == 1.0F) {
			return Vec3D.createVector(this.posX, this.posY, this.posZ);
		} else {
			double var2 = this.prevPosX + (this.posX - this.prevPosX) * (double)var1;
			double var4 = this.prevPosY + (this.posY - this.prevPosY) * (double)var1;
			double var6 = this.prevPosZ + (this.posZ - this.prevPosZ) * (double)var1;
			return Vec3D.createVector(var2, var4, var6);
		}
	} }
class MC {Player thePlayer=new Player();}
class Provider {boolean func_28112_c(){return true;}}
class World {Provider worldProvider=new Provider();}
class GL11 {
 static final int GL_TEXTURE_2D=1;static float translation;static int color;static float r,g,b;
 static void glPushMatrix(){}static void glPopMatrix(){translation=0;}
 static void glTranslatef(float x,float y,float z){translation=y;}
 static void glColor3f(float a,float c,float d){r=a;g=c;b=d;}
 static int rgb(float a,float b,float c){return ((int)(a*255F+.5F))|((int)(b*255F+.5F)<<8)|((int)(c*255F+.5F)<<16);}
 static void glCallList(int list){LowerOracle.out.append("P,").append(Integer.toUnsignedString(Float.floatToRawIntBits(-16F+translation))).append(',').append(Integer.toUnsignedString(rgb(r,g,b))).append(';');}
}
class Tessellator {
 int count;float[] v=new float[12];void startDrawingQuads(){count=0;}void setColorRGBA_I(int color,int alpha){GL11.r=GL11.g=GL11.b=0;}
 void addVertex(double x,double y,double z){v[count++]=(float)x;v[count++]=(float)y;v[count++]=(float)z;if(count==12){LowerOracle.out.append("Q");for(float a:v)LowerOracle.out.append(',').append(Integer.toUnsignedString(Float.floatToRawIntBits(a)));LowerOracle.out.append(',').append(Integer.toUnsignedString(GL11.rgb(GL11.r,GL11.g,GL11.b))).append(';');count=0;}}
 void draw(){}
}
public class LowerOracle {
 static StringBuilder out;MC mc=new MC();World worldObj=new World();int glSkyList2=1;
 void lower(float var1,float var3,float var4,float var5){Tessellator var21=new Tessellator();float var9,var10,var11;GL11.glColor3f(0,0,0);double var23 = this.mc.thePlayer.getPosition(var1).yCoord - 63.0D;
			if(var23 < 0.0D) {
				GL11.glPushMatrix();
				GL11.glTranslatef(0.0F, 12.0F, 0.0F);
				GL11.glCallList(this.glSkyList2);
				GL11.glPopMatrix();
				var9 = 1.0F;
				var10 = -((float)(var23 + 65.0D));
				var11 = -var9;
				var21.startDrawingQuads();
				var21.setColorRGBA_I(0, 255);
				var21.addVertex((double)(-var9), (double)var10, (double)var9);
				var21.addVertex((double)var9, (double)var10, (double)var9);
				var21.addVertex((double)var9, (double)var11, (double)var9);
				var21.addVertex((double)(-var9), (double)var11, (double)var9);
				var21.addVertex((double)(-var9), (double)var11, (double)(-var9));
				var21.addVertex((double)var9, (double)var11, (double)(-var9));
				var21.addVertex((double)var9, (double)var10, (double)(-var9));
				var21.addVertex((double)(-var9), (double)var10, (double)(-var9));
				var21.addVertex((double)var9, (double)var11, (double)(-var9));
				var21.addVertex((double)var9, (double)var11, (double)var9);
				var21.addVertex((double)var9, (double)var10, (double)var9);
				var21.addVertex((double)var9, (double)var10, (double)(-var9));
				var21.addVertex((double)(-var9), (double)var10, (double)(-var9));
				var21.addVertex((double)(-var9), (double)var10, (double)var9);
				var21.addVertex((double)(-var9), (double)var11, (double)var9);
				var21.addVertex((double)(-var9), (double)var11, (double)(-var9));
				var21.addVertex((double)(-var9), (double)var11, (double)(-var9));
				var21.addVertex((double)(-var9), (double)var11, (double)var9);
				var21.addVertex((double)var9, (double)var11, (double)var9);
				var21.addVertex((double)var9, (double)var11, (double)(-var9));
				var21.draw();
			}

			if(this.worldObj.worldProvider.func_28112_c()) {
				GL11.glColor3f(var3 * 0.2F + 0.04F, var4 * 0.2F + 0.04F, var5 * 0.6F + 0.1F);
			} else {
				GL11.glColor3f(var3, var4, var5);
			}

			GL11.glPushMatrix();
			GL11.glTranslatef(0.0F, -((float)(var23 - 16.0D)), 0.0F);
			GL11.glCallList(this.glSkyList2);
			GL11.glPopMatrix();
			}
 public static void main(String[] args)throws Exception{Scanner in=new Scanner(System.in);LowerOracle o=new LowerOracle();while(in.hasNext()){
 o.mc.thePlayer.prevPosY=Double.longBitsToDouble(Long.parseUnsignedLong(in.next(),16));o.mc.thePlayer.posY=Double.longBitsToDouble(Long.parseUnsignedLong(in.next(),16));float p=Float.intBitsToFloat(Integer.parseUnsignedInt(in.next(),16));float r=Float.intBitsToFloat(Integer.parseUnsignedInt(in.next(),16)),g=Float.intBitsToFloat(Integer.parseUnsignedInt(in.next(),16)),b=Float.intBitsToFloat(Integer.parseUnsignedInt(in.next(),16));
 out=new StringBuilder();o.lower(p,r,g,b);System.out.println(Long.toHexString(Double.doubleToRawLongBits(o.mc.thePlayer.getPosition(p).yCoord))+":"+out);}}
}
