pipeline {
    agent none

    stages {
        stage('Build') {
            parallel {
                stage('Build Linux') {
                    agent { label '24.04' }
                    environment {
                        SKIP_NEXUS_UPLOAD = '1'
                    }
                    steps {
                        sh './build-linux.sh'
                        stash includes: 'dist/*.deb', name: 'linux-deb'
                    }
                }

                stage('Build Windows') {
                    agent { label '24.04' }
                    steps {
                        sh './install-prereqs.sh --mode windows'
                        sh './build-windows.sh'
                        stash includes: 'dist/*-win64.exe', name: 'windows-exe'
                    }
                }

                stage('Build Android') {
                    agent { label '24.04' }
                    steps {
                        sh './install-prereqs.sh --mode android'
                        sh './build-android.sh'
                        stash includes: 'dist/*.apk, dist/*.aab', name: 'android-pkg'
                    }
                }
            }
        }

        stage('Archive & Deploy') {
            agent { label '24.04' }
            steps {
                sh 'rm -rf dist'
                unstash 'linux-deb'
                unstash 'windows-exe'
                unstash 'android-pkg'
                archiveArtifacts artifacts: 'dist/*.deb, dist/*-win64.exe, dist/*.apk, dist/*.aab', fingerprint: true

                sh '''
                    DEB_FILE="$(ls -1 dist/*.deb | head -n 1)"
                    ./scripts/upload-nexus.sh "${DEB_FILE}"
                '''
            }
        }
    }
}
