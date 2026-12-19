import com.android.apksig.ApkSigner;
import com.android.apksig.ApkVerifier;
import java.io.File;
import java.io.FileInputStream;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.cert.X509Certificate;
import java.util.Collections;

/** 用 apksig 给 APK 打 v2 签名（没有 build-tools 的 apksigner 时用）。
 *  用法：java -cp apksig.jar;signer Sign <keystore> <in.apk> <out.apk>（keystore: PKCS12, storepass/keypass 都是 android, alias key） */
public class Sign {
    public static void main(String[] a) throws Exception {
        KeyStore ks = KeyStore.getInstance("PKCS12");
        try (FileInputStream in = new FileInputStream(a[0])) { ks.load(in, "android".toCharArray()); }
        PrivateKey pk = (PrivateKey) ks.getKey("key", "android".toCharArray());
        X509Certificate cert = (X509Certificate) ks.getCertificate("key");
        ApkSigner.SignerConfig cfg = new ApkSigner.SignerConfig.Builder("key", pk, Collections.singletonList(cert)).build();
        new ApkSigner.Builder(Collections.singletonList(cfg))
                .setInputApk(new File(a[1]))
                .setOutputApk(new File(a[2]))
                .setMinSdkVersion(26)
                .setV1SigningEnabled(false)
                .setV2SigningEnabled(true)
                .build().sign();
        ApkVerifier.Result r = new ApkVerifier.Builder(new File(a[2])).build().verify();
        System.out.println("verified=" + r.isVerified() + " errors=" + r.getErrors());
    }
}
